#include "frontend.h"
#include "source_version.h"
#include "spec.h"
#include "value_source.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define INVALID SIZE_MAX
#define EXPRESSION_LIMIT 256u
#define BLOCK_LIMIT 128u

/* Checked here and lowered to integer function indices before code generation. */
#define CALLABLE_INT ((MdType)(MD_FLOAT + 1))
#define CALLABLE_FLOAT ((MdType)(MD_FLOAT + 2))
#define CALL_INT INVALID
#define CALL_FLOAT (INVALID - 1)

/* Optionals lower to text. The empty representation is reserved for None. */
#define OPTIONAL_BASE (MD_FLOAT + 3)
#define NONE_TYPE ((MdType)(OPTIONAL_BASE + 4))
#define TUPLE_BASE (OPTIONAL_BASE + 5)
#define TUPLE_ITEMS_MAX 32u

typedef enum {
    BOX_FLOAT, UNWRAP_INT, UNWRAP_BOOL, UNWRAP_TEXT, UNWRAP_FLOAT,
    DISPLAY_SCALAR, DISPLAY_TEXT, DISPLAY_FLOAT, TUPLE_FIELD, TUPLE_READ, TUPLE_LENGTH,
    VALUE_FUNCTION_COUNT
} ValueFunction;

struct MdTupleType {
    size_t count;
    MdType items[];
};

typedef struct {
    size_t *items;
    size_t count, capacity;
} Presence;

typedef struct {
    size_t *items;
    size_t count, capacity;
    Presence present;
} Scope;

typedef struct {
    const char *path;
    MdCheckError *capture;
} Diagnostics;

typedef struct {
    MdSource *source;
    Scope *scope;
    const Diagnostics *diagnostics;
    const char *line_start, *next;
    size_t line, nodes, first_function;
    bool english, failed;
} Parser;

typedef struct {
    const char *text;
    size_t size;
} Word;

static bool error_at(const Diagnostics *diagnostics, size_t line, size_t column, const char *message) {
    if (diagnostics->capture) *diagnostics->capture = (MdCheckError){line, column, message};
    else fprintf(stderr, "%s:%zu:%zu: error: %s\n", diagnostics->path, line, column, message);
    return false;
}

static size_t reject(Parser *parser, const char *message) {
    if (!parser->failed) {
        error_at(parser->diagnostics, parser->line, (size_t)(parser->next - parser->line_start) + 1, message);
        parser->failed = true;
    }
    return INVALID;
}

static void *reserve(void *items, size_t count, size_t *capacity, size_t width) {
    if (count < *capacity) return items;
    if (*capacity > SIZE_MAX / 2) return NULL;
    size_t next = *capacity ? *capacity * 2 : 16;
    if (next > SIZE_MAX / width) return NULL;
    void *result = realloc(items, next * width);
    if (result) *capacity = next;
    return result;
}

static size_t presence_index(const Presence *present, size_t variable) {
    for (size_t i = 0; i < present->count; ++i) {
        if (present->items[i] == variable) return i;
    }
    return INVALID;
}

static bool mark_present(Parser *parser, size_t variable) {
    Presence *present = &parser->scope->present;
    if (presence_index(present, variable) != INVALID) return true;
    size_t *items = reserve(present->items, present->count, &present->capacity, sizeof(*items));
    if (!items) {
        reject(parser, "out of memory");
        return false;
    }
    present->items = items;
    items[present->count++] = variable;
    return true;
}

static void forget_presence(Presence *present, size_t variable) {
    size_t i = presence_index(present, variable);
    if (i != INVALID) present->items[i] = present->items[--present->count];
}

static bool save_presence(Parser *parser, Presence *saved) {
    const Presence *present = &parser->scope->present;
    *saved = (Presence){0};
    if (!present->count) return true;
    saved->items = malloc(present->count * sizeof(*saved->items));
    if (!saved->items) {
        reject(parser, "out of memory");
        return false;
    }
    saved->count = saved->capacity = present->count;
    memcpy(saved->items, present->items, present->count * sizeof(*saved->items));
    return true;
}

static void restore_presence(Parser *parser, Presence saved) {
    free(parser->scope->present.items);
    parser->scope->present = saved;
}

static char *copy_word(Word word) {
    char *result = malloc(word.size + 1);
    if (result) {
        memcpy(result, word.text, word.size);
        result[word.size] = '\0';
    }
    return result;
}

static bool white(char ch) {
    return ch == ' ' || ch == '\t';
}

static bool digit(char ch) {
    return ch >= '0' && ch <= '9';
}

static bool name_start(char ch) {
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
}

static bool name_part(char ch) {
    return name_start(ch) || digit(ch);
}

static const char *skip_white(const char *text) {
    while (white(*text)) ++text;
    return text;
}

static void trim_right(char *line, size_t length) {
    while (length && (line[length - 1] == '\r' || line[length - 1] == '\n' || white(line[length - 1]))) {
        line[--length] = '\0';
    }
}

static bool same(Word word, const char *text) {
    return strlen(text) == word.size && memcmp(word.text, text, word.size) == 0;
}

static char lower_ascii(char ch) {
    return ch >= 'A' && ch <= 'Z' ? (char)(ch + ('a' - 'A')) : ch;
}

static bool case_prefix(const char *text, const char *prefix, size_t size) {
    for (size_t i = 0; i < size; ++i) {
        if (!text[i] || lower_ascii(text[i]) != lower_ascii(prefix[i])) return false;
    }
    return true;
}

static bool case_equal(const char *text, const char *expected) {
    size_t size = strlen(expected);
    return case_prefix(text, expected, size) && !text[size];
}

static bool take(Parser *parser, char ch) {
    parser->next = skip_white(parser->next);
    if (*parser->next != ch) return false;
    ++parser->next;
    return true;
}

static bool keyword(Parser *parser, const char *text) {
    const char *start = skip_white(parser->next);
    size_t size = strlen(text);
    bool matches = parser->english ? case_prefix(start, text, size) : strncmp(start, text, size) == 0;
    if (!matches || name_part(start[size])) return false;
    parser->next = start + size;
    return true;
}

static Word word_at(Parser *parser) {
    const char *start = parser->next = skip_white(parser->next);
    if (name_start(*start)) {
        do { ++parser->next; } while (name_part(*parser->next));
    }
    return (Word){start, (size_t)(parser->next - start)};
}

static size_t variable(const Parser *parser, Word name) {
    for (size_t i = parser->scope->count; i > 0; --i) {
        size_t index = parser->scope->items[i - 1];
        if (same(name, parser->source->variables[index].name)) return index;
    }
    return INVALID;
}

static size_t function_named(const MdSource *source, Word name, size_t first) {
    for (size_t i = first; i < source->function_count; ++i) {
        if (same(name, source->functions[i].name)) return i;
    }
    return INVALID;
}

static bool activate(Parser *parser, size_t index) {
    Scope *scope = parser->scope;
    size_t *items = reserve(scope->items, scope->count, &scope->capacity, sizeof(*items));
    if (!items) {
        reject(parser, "out of memory");
        return false;
    }
    scope->items = items;
    items[scope->count++] = index;
    return true;
}

static size_t new_variable(Parser *parser, Word name, MdType type) {
    MdSource *source = parser->source;
    MdVariable *items = reserve(source->variables, source->variable_count,
                                &source->variable_capacity, sizeof(*items));
    if (!items) return reject(parser, "out of memory");
    source->variables = items;
    MdParameter *parameters = reserve(source->parameters, source->variable_count,
                                      &source->parameter_capacity, sizeof(*parameters));
    if (!parameters) return reject(parser, "out of memory");
    source->parameters = parameters;
    char *identifier = copy_word(name);
    if (!identifier) return reject(parser, "out of memory");
    size_t index = source->variable_count++;
    items[index] = (MdVariable){identifier, type};
    parameters[index] = (MdParameter){.fallback = INVALID};
    return index;
}

static size_t declare(Parser *parser, Word name, MdType type) {
    size_t index = new_variable(parser, name, type);
    return index != INVALID && activate(parser, index) ? index : INVALID;
}

static size_t push_expr(Parser *parser, MdExpr expr) {
    MdSource *source = parser->source;
    MdExpr *items = reserve(source->expressions, source->expression_count,
                            &source->expression_capacity, sizeof(*items));
    if (!items) return reject(parser, "out of memory");
    source->expressions = items;
    items[source->expression_count] = expr;
    return source->expression_count++;
}

static bool string_char(Parser *parser, char *out) {
    char ch = *parser->next++;
    if (ch == '\\') {
        switch (*parser->next) {
        case 'n': ch = '\n'; break;
        case 'r': ch = '\r'; break;
        case 't': ch = '\t'; break;
        case '\\': case '\'': case '"': ch = *parser->next; break;
        default:
            reject(parser, *parser->next ? "unsupported string escape in the native compiler"
                                         : "unterminated string literal");
            return false;
        }
        ++parser->next;
    }
    *out = ch;
    return true;
}

static size_t string_literal(Parser *parser, const char *text, size_t length) {
    char *value = copy_word((Word){text, length});
    if (!value) return reject(parser, "out of memory");
    size_t result = push_expr(parser, (MdExpr){.kind = MD_STRING, .type = MD_TEXT, .value.text = value});
    if (result == INVALID) free(value);
    return result;
}

static size_t none_literal(Parser *parser) {
    size_t none = string_literal(parser, "", 0);
    if (none != INVALID) parser->source->expressions[none].type = NONE_TYPE;
    return none;
}

static bool code_end(const Parser *parser) {
    const char *next = skip_white(parser->next);
    return !*next || *next == '#';
}

static size_t read_string(Parser *parser) {
    char quote = *parser->next++;
    char *value = malloc(strlen(parser->next) + 1);
    if (!value) return reject(parser, "out of memory");
    size_t length = 0, result = INVALID;
    while (*parser->next && *parser->next != quote) {
        if (parser->english && (*parser->next == '{' || *parser->next == '}')) {
            reject(parser, "the scalar reader has no placeholders in text");
            break;
        }
        if (!string_char(parser, &value[length++])) break;
    }
    if (*parser->next == quote && !parser->failed) {
        ++parser->next;
        result = string_literal(parser, value, length);
    } else {
        reject(parser, "unterminated string literal");
    }
    free(value);
    return result;
}

static size_t read_integer(Parser *parser) {
    char *end;
    errno = 0;
    intmax_t value = strtoimax(parser->next, &end, 10);
    if (errno == ERANGE || value < INT64_MIN || value > INT64_MAX) {
        return reject(parser, "integer literal is outside the signed 64-bit range");
    }
    const char *digits = parser->next + (*parser->next == '-');
    if (*digits == '0') {
        while (*digits == '0') ++digits;
        if (digits != end) return reject(parser, "a decimal integer cannot have leading zeroes");
    }
    parser->next = end;
    return push_expr(parser, (MdExpr){.kind = MD_INTEGER, .type = MD_INT, .value.integer = (int64_t)value});
}

static size_t read_number(Parser *parser) {
    const char *start = parser->next;
    const char *end = start;
    while (digit(*end)) ++end;
    bool floating = false;
    if (*end == '.' && (!parser->english || digit(end[1]) || end[1] == 'e' || end[1] == 'E')) {
        floating = true;
        ++end;
        while (digit(*end)) ++end;
    }
    if (*end == 'e' || *end == 'E') {
        floating = true;
        ++end;
        if (*end == '+' || *end == '-') ++end;
        if (!digit(*end)) return reject(parser, "a decimal exponent needs digits");
        while (digit(*end)) ++end;
    }
    if (!floating) return read_integer(parser);

    char *converted;
    double value = strtod(start, &converted);
    if (converted != end || !isfinite(value)) {
        return reject(parser, "the native compiler needs a finite decimal float literal");
    }
    parser->next = end;
    return push_expr(parser, (MdExpr){.kind = MD_FLOAT_LITERAL, .type = MD_FLOAT, .value.floating = value});
}

static bool numeric(MdType type) {
    return type == MD_INT || type == MD_FLOAT;
}

static bool callable(MdType type) {
    return type == CALLABLE_INT || type == CALLABLE_FLOAT;
}

static bool optional(MdType type) {
    return type >= (MdType)OPTIONAL_BASE && type < NONE_TYPE;
}

static MdType optional_of(MdType type) {
    return (MdType)(OPTIONAL_BASE + type);
}

static MdType present_type(MdType type) {
    return (MdType)(type - OPTIONAL_BASE);
}

static bool tuple_type(MdType type) {
    return type >= (MdType)TUPLE_BASE;
}

static const MdTupleType *tuple_layout(const MdSource *source, MdType type) {
    return source->tuples[(size_t)type - TUPLE_BASE];
}

static bool intern_tuple(Parser *parser, const MdType *items, size_t count, MdType *type) {
    MdSource *source = parser->source;
    size_t index = 0;
    for (; index < source->tuple_count; ++index) {
        const MdTupleType *existing = source->tuples[index];
        if (existing->count == count && memcmp(existing->items, items, count * sizeof(*items)) == 0) break;
    }
    if (index == source->tuple_count) {
        if (index >= INT_MAX - TUPLE_BASE) {
            reject(parser, "too many tuple types");
            return false;
        }
        MdTupleType **tuples = reserve(source->tuples, index, &source->tuple_capacity, sizeof(*tuples));
        if (!tuples) {
            reject(parser, "out of memory");
            return false;
        }
        source->tuples = tuples;
        MdTupleType *tuple = malloc(sizeof(*tuple) + count * sizeof(*items));
        if (!tuple) {
            reject(parser, "out of memory");
            return false;
        }
        tuple->count = count;
        memcpy(tuple->items, items, count * sizeof(*items));
        tuples[source->tuple_count++] = tuple;
    }
    *type = (MdType)(TUPLE_BASE + index);
    return true;
}

static size_t runtime_call(Parser *parser, ValueFunction function, MdType type, size_t first, size_t second);

static size_t optional_call(Parser *parser, ValueFunction function, MdType type, size_t value) {
    return runtime_call(parser, function, type, value, INVALID);
}

static size_t unwrap_value(Parser *parser, size_t value, MdType type) {
    static const ValueFunction unwrap[] = {UNWRAP_INT, UNWRAP_BOOL, UNWRAP_TEXT, UNWRAP_FLOAT};
    MdType present = present_type(type);
    return optional_call(parser, unwrap[present], present, value);
}

static bool known_present(const Parser *parser, const MdExpr *expr) {
    return expr->kind == MD_VARIABLE && optional(expr->type) &&
           presence_index(&parser->scope->present, expr->value.variable) != INVALID;
}

static size_t narrow(Parser *parser, size_t value) {
    const MdExpr *expr = &parser->source->expressions[value];
    return known_present(parser, expr) ? unwrap_value(parser, value, expr->type) : value;
}

static size_t convert_tuple(Parser *parser, size_t value, MdType type, const char *message);

static size_t convert_type(Parser *parser, size_t index, MdType type, const char *message) {
    MdType from = parser->source->expressions[index].type;
    if (from == type) return index;
    if (tuple_type(type) && tuple_type(from)) return convert_tuple(parser, index, type, message);
    if ((type <= MD_FLOAT || type == optional_of(MD_FLOAT)) && optional(from)) {
        index = narrow(parser, index);
        if (index == INVALID) return INVALID;
        from = parser->source->expressions[index].type;
        if (from == type) return index;
    }
    if (from == MD_INT && type == MD_FLOAT) {
        return push_expr(parser, (MdExpr){.kind = MD_TO_FLOAT, .type = MD_FLOAT, .value.operands.left = index});
    }
    if (optional(type)) {
        if (from == NONE_TYPE) return index;
        if (present_type(type) == MD_FLOAT && from == MD_INT) {
            index = convert_type(parser, index, MD_FLOAT, message);
            if (index == INVALID) return INVALID;
            from = MD_FLOAT;
        }
        if (from == present_type(type)) {
            if (from == MD_FLOAT) return optional_call(parser, BOX_FLOAT, type, index);
            if (from == MD_TEXT) {
                size_t prefix = string_literal(parser, "+", 1);
                if (prefix == INVALID) return INVALID;
                return push_expr(parser, (MdExpr){.kind = MD_CONCAT, .type = type,
                                                  .value.operands = {prefix, index}});
            }
            return push_expr(parser, (MdExpr){.kind = MD_TO_TEXT, .type = type, .value.operands.left = index});
        }
    }
    return reject(parser, message);
}

static size_t expression(Parser *parser, unsigned precedence);
static size_t temporary_ref(Parser *parser, size_t initializer);
static size_t bind(Parser *parser, size_t reference, size_t initializer, size_t body);

static size_t as_text(Parser *parser, size_t value) {
    MdType type = parser->source->expressions[value].type;
    if (type == MD_TEXT) return value;
    if (callable(type)) return reject(parser, "named functions cannot be converted to text");
    if (tuple_type(type)) return reject(parser, "print or format the individual tuple items");
    if (type == NONE_TYPE && parser->source->expressions[value].kind == MD_STRING) {
        return string_literal(parser, "None", 4);
    }
    if (type == NONE_TYPE || optional(type)) {
        ValueFunction display = DISPLAY_SCALAR;
        if (type == optional_of(MD_TEXT)) display = DISPLAY_TEXT;
        if (type == optional_of(MD_FLOAT)) display = DISPLAY_FLOAT;
        return optional_call(parser, display, MD_TEXT, value);
    }
    return push_expr(parser, (MdExpr){.kind = MD_TO_TEXT, .type = MD_TEXT, .value.operands.left = value});
}

static size_t join_text(Parser *parser, size_t left, size_t right) {
    if (right == INVALID || left == INVALID) return right;
    return push_expr(parser, (MdExpr){.kind = MD_CONCAT, .type = MD_TEXT, .value.operands = {left, right}});
}

static size_t read_interpolated(Parser *parser) {
    ++parser->next;
    char quote = *parser->next++;
    char *literal = malloc(strlen(parser->next) + 1);
    if (!literal) return reject(parser, "out of memory");
    size_t length = 0, result = INVALID;
    while (*parser->next && *parser->next != quote && !parser->failed) {
        char ch = *parser->next;
        if ((ch == '{' || ch == '}') && parser->next[1] == ch) {
            literal[length++] = ch;
            parser->next += 2;
        } else if (ch == '{') {
            if (length) {
                result = join_text(parser, result, string_literal(parser, literal, length));
                if (result == INVALID) break;
                length = 0;
            }
            ++parser->next;
            size_t value = expression(parser, 1);
            if (value == INVALID) break;
            if (!take(parser, '}')) {
                reject(parser, "expected } after the interpolated expression");
                break;
            }
            result = join_text(parser, result, as_text(parser, value));
        } else if (ch == '}') {
            reject(parser, "write }} for a literal closing brace");
        } else if (string_char(parser, &literal[length])) {
            ++length;
        }
    }
    if (!parser->failed && *parser->next == quote) {
        ++parser->next;
        if (length || result == INVALID) result = join_text(parser, result, string_literal(parser, literal, length));
    } else {
        result = reject(parser, "unterminated interpolated string");
    }
    free(literal);
    return result;
}

typedef struct { size_t first, last, count; } Arguments;

static bool append_argument(Parser *parser, Arguments *result, size_t value) {
    MdSource *source = parser->source;
    MdArgument *items = reserve(source->arguments, source->argument_count,
                                &source->argument_capacity, sizeof(*items));
    if (!items) {
        reject(parser, "out of memory");
        return false;
    }
    source->arguments = items;
    size_t index = source->argument_count++;
    items[index] = (MdArgument){value, INVALID};
    if (result->first == INVALID) result->first = index;
    else items[result->last].next = index;
    result->last = index;
    ++result->count;
    return true;
}

static size_t runtime_call(Parser *parser, ValueFunction function, MdType type, size_t first, size_t second) {
    Arguments arguments = {INVALID, INVALID, 0};
    if (!append_argument(parser, &arguments, first) ||
        (second != INVALID && !append_argument(parser, &arguments, second))) return INVALID;
    return push_expr(parser, (MdExpr){.kind = MD_CALL, .type = type,
                     .value.call = {CALL_FLOAT - 1 - (size_t)function, arguments.first}});
}

static bool argument_list(Parser *parser, Arguments *result, bool parentheses) {
    *result = (Arguments){INVALID, INVALID, 0};
    if (parentheses && take(parser, ')')) return true;

    for (;;) {
        size_t value = expression(parser, 1);
        if (value == INVALID || !append_argument(parser, result, value)) return false;
        if (parentheses && take(parser, ')')) return true;
        if (!take(parser, ',')) break;
        if (parentheses && take(parser, ')')) return true;
    }
    if (!parentheses) return true;
    reject(parser, "expected a comma or closing parenthesis");
    return false;
}

static size_t scalar_builtin(Parser *parser, MdExprKind kind) {
    Arguments arguments;
    if (!argument_list(parser, &arguments, true)) return INVALID;
    if (kind == MD_MIN || kind == MD_MAX) {
        if (arguments.count < 2) return reject(parser, "min and max need at least two numbers");
    } else if (kind == MD_UTF8_BYTE) {
        if (arguments.count != 2) return reject(parser, "utf8_byte needs text and a byte offset");
    } else if (kind == MD_ROUND_INT) {
        if (arguments.count < 1 || arguments.count > 2) return reject(parser, "round needs one or two arguments");
    } else if (arguments.count != 1) {
        return reject(parser, "this function needs one argument");
    }

    MdSource *source = parser->source;
    if (kind != MD_TO_TEXT) {
        for (size_t arg = arguments.first; arg != INVALID; arg = source->arguments[arg].next) {
            size_t value = narrow(parser, source->arguments[arg].expression);
            if (value == INVALID) return INVALID;
            source->arguments[arg].expression = value;
        }
    }
    size_t first = source->arguments[arguments.first].expression;
    MdType type = source->expressions[first].type;
    if (kind == MD_TO_TEXT) return as_text(parser, first);
    if (kind == MD_UTF8_CHAR) {
        if (type != MD_INT) return reject(parser, "utf8_char needs an integer code point");
        return push_expr(parser, (MdExpr){.kind = kind, .type = MD_TEXT, .value.operands.left = first});
    }
    if (kind == MD_FAILURE) {
        if (type != MD_TEXT) return reject(parser, "fail needs a text diagnostic");
        return push_expr(parser, (MdExpr){.kind = kind, .type = MD_TEXT, .value.operands.left = first});
    }
    if (kind == MD_LENGTH) {
        if (tuple_type(type)) return runtime_call(parser, TUPLE_LENGTH, MD_INT, first, INVALID);
        if (type != MD_TEXT) return reject(parser, "len needs text or a fixed-size tuple");
        return push_expr(parser, (MdExpr){.kind = kind, .type = MD_INT, .value.operands.left = first});
    }
    if (kind == MD_UTF8_BYTE) {
        size_t offset = source->arguments[arguments.last].expression;
        if (type != MD_TEXT || source->expressions[offset].type != MD_INT) {
            return reject(parser, "utf8_byte needs a string and an integer offset");
        }
        return push_expr(parser, (MdExpr){.kind = kind, .type = MD_INT, .value.operands = {first, offset}});
    }
    if (!numeric(type)) return reject(parser, "this function needs a number");
    if (kind == MD_ABS) {
        return push_expr(parser, (MdExpr){.kind = kind, .type = type, .value.operands.left = first});
    }
    if (kind == MD_ROUND_INT) {
        first = convert_type(parser, first, MD_FLOAT, "round needs a number");
        if (first == INVALID) return INVALID;
        if (arguments.count == 1) {
            return push_expr(parser, (MdExpr){.kind = kind, .type = MD_INT, .value.operands.left = first});
        }
        size_t digits = source->arguments[arguments.last].expression;
        if (source->expressions[digits].type != MD_INT) return reject(parser, "round precision must be an integer");
        return push_expr(parser, (MdExpr){.kind = MD_ROUND_TO, .type = MD_FLOAT, .value.operands = {first, digits}});
    }
    for (size_t arg = arguments.first; arg != INVALID; arg = source->arguments[arg].next) {
        MdType current = source->expressions[source->arguments[arg].expression].type;
        if (!numeric(current)) return reject(parser, "the native compiler currently supports min and max on numbers");
        if (current == MD_FLOAT) type = MD_FLOAT;
    }
    size_t result = convert_type(parser, first, type, "expected a number");
    for (size_t arg = source->arguments[arguments.first].next; arg != INVALID && result != INVALID;
         arg = source->arguments[arg].next) {
        size_t value = convert_type(parser, source->arguments[arg].expression, type, "expected a number");
        if (value == INVALID) return INVALID;
        result = push_expr(parser, (MdExpr){.kind = kind, .type = type, .value.operands = {result, value}});
    }
    return result;
}

static size_t variable_ref(Parser *parser, size_t index) {
    return push_expr(parser, (MdExpr){.kind = MD_VARIABLE, .type = parser->source->variables[index].type,
                                    .value.variable = index});
}

static size_t call_value(Parser *parser, size_t index) {
    MdType type = parser->source->variables[index].type;
    MdType parameter = type == CALLABLE_FLOAT ? MD_FLOAT : MD_INT;
    size_t function = type == CALLABLE_FLOAT ? CALL_FLOAT : CALL_INT;
    Arguments arguments;
    if (!argument_list(parser, &arguments, true)) return INVALID;
    if (arguments.count != 1) return reject(parser, "this callable needs one argument");
    size_t value = convert_type(parser, parser->source->arguments[arguments.first].expression, parameter,
                                "argument type does not match the callable parameter type");
    if (value == INVALID) return INVALID;
    parser->source->arguments[arguments.first].expression = value;
    size_t reference = variable_ref(parser, index);
    if (reference == INVALID || !append_argument(parser, &arguments, reference)) return INVALID;
    return push_expr(parser, (MdExpr){.kind = MD_CALL, .type = MD_TEXT,
                                     .value.call = {function, arguments.first}});
}

static size_t unwrap_expression(Parser *parser) {
    size_t value = expression(parser, 1);
    if (value == INVALID) return INVALID;
    take(parser, ',');
    if (!take(parser, ')')) return reject(parser, "unwrap takes one optional value");
    MdType type = parser->source->expressions[value].type;
    if (!optional(type)) return reject(parser, "unwrap takes one optional value");
    return unwrap_value(parser, value, type);
}

typedef struct {
    size_t value, reference, previous;
} CallArgument;

static Word argument_keyword(Parser *parser) {
    const char *saved = parser->next;
    Word name = word_at(parser);
    const char *after = skip_white(parser->next);
    if (name.size && after[0] == '=' && after[1] != '=') {
        parser->next = after + 1;
        return name;
    }
    parser->next = saved;
    return (Word){0};
}

static bool supplied_arguments(Parser *parser, const MdFunction *signature, CallArgument *slots,
                               size_t *last, bool *has_keywords) {
    MdSource *source = parser->source;
    size_t first = signature->first_parameter, count = signature->parameter_count;
    size_t position = 0;
    while (!take(parser, ')')) {
        Word keyword_name = argument_keyword(parser);
        size_t slot = position;
        if (keyword_name.size) {
            *has_keywords = true;
            for (slot = 0; slot < count; ++slot) {
                if (same(keyword_name, source->variables[first + slot].name)) break;
            }
            if (slot == count || source->parameters[first + slot].kind == MD_PARAM_POSITIONAL) {
                reject(parser, "unknown keyword argument or positional-only parameter");
                return false;
            }
        } else if (*has_keywords || slot == count || source->parameters[first + slot].kind == MD_PARAM_KEYWORD) {
            reject(parser, *has_keywords ? "positional argument follows a keyword argument"
                                         : "wrong number of positional arguments for this function");
            return false;
        } else ++position;
        if (slots[slot].value != INVALID) {
            reject(parser, "parameter was supplied more than once");
            return false;
        }
        size_t value = expression(parser, 1);
        if (value == INVALID) return false;
        value = convert_type(parser, value, source->variables[first + slot].type,
                             "argument type does not match the parameter type");
        if (value == INVALID) return false;
        slots[slot] = (CallArgument){value, INVALID, *last};
        *last = slot;
        if (take(parser, ')')) break;
        if (!take(parser, ',')) {
            reject(parser, "expected a comma or closing parenthesis");
            return false;
        }
    }
    return true;
}

static size_t bound_call(Parser *parser, size_t function) {
    MdSource *source = parser->source;
    const MdFunction *signature = &source->functions[function];
    size_t count = signature->parameter_count;
    CallArgument small[16];
    CallArgument *slots = count <= sizeof small / sizeof *small ? small : calloc(count, sizeof(*slots));
    if (!slots) return reject(parser, "out of memory");
    for (size_t i = 0; i < count; ++i) slots[i].value = INVALID;
    size_t last = INVALID;
    bool keywords = false;
    bool ok = supplied_arguments(parser, signature, slots, &last, &keywords);
    Arguments arguments = {INVALID, INVALID, 0};
    for (size_t i = 0; ok && i < count; ++i) {
        size_t value = slots[i].value;
        if (value == INVALID) {
            value = source->parameters[signature->first_parameter + i].fallback;
            if (value == INVALID) {
                reject(parser, "missing required argument");
                ok = false;
                break;
            }
        } else if (keywords && source->expressions[value].kind != MD_INTEGER &&
                   source->expressions[value].kind != MD_FLOAT_LITERAL &&
                   source->expressions[value].kind != MD_BOOLEAN && source->expressions[value].kind != MD_STRING) {
            /* Evaluate supplied arguments in source order before calling with parameter order. */
            value = slots[i].reference = temporary_ref(parser, value);
        }
        ok = value != INVALID && append_argument(parser, &arguments, value);
    }
    size_t result = ok ? push_expr(parser, (MdExpr){.kind = MD_CALL, .type = signature->type,
                                                   .value.call = {function, arguments.first}}) : INVALID;
    for (size_t i = last; result != INVALID && i != INVALID && keywords; i = slots[i].previous) {
        if (slots[i].reference != INVALID) result = bind(parser, slots[i].reference, slots[i].value, result);
    }
    if (slots != small) free(slots);
    return result;
}

static size_t call_expression(Parser *parser, Word name) {
    MdSource *source = parser->source;
    size_t index = variable(parser, name);
    if (index != INVALID && callable(source->variables[index].type)) return call_value(parser, index);
    if (same(name, "len")) return scalar_builtin(parser, MD_LENGTH);
    if (same(name, "utf8_byte")) return scalar_builtin(parser, MD_UTF8_BYTE);
    if (same(name, "utf8_char")) return scalar_builtin(parser, MD_UTF8_CHAR);
    if (same(name, "fail")) return scalar_builtin(parser, MD_FAILURE);
    if (same(name, "str")) return scalar_builtin(parser, MD_TO_TEXT);
    if (same(name, "abs")) return scalar_builtin(parser, MD_ABS);
    if (same(name, "min")) return scalar_builtin(parser, MD_MIN);
    if (same(name, "max")) return scalar_builtin(parser, MD_MAX);
    if (same(name, "round")) return scalar_builtin(parser, MD_ROUND_INT);
    size_t function = function_named(source, name, parser->first_function);
    if (function == INVALID && same(name, "unwrap")) return unwrap_expression(parser);
    if (function == INVALID && (same(name, "read_line") || same(name, "arguments") || same(name, "read_text") ||
                                same(name, "write_text") || same(name, "file_exists"))) {
        /* GLSL and HLSL build on this checker: a shader has no standard input, arguments or files. */
        return reject(parser, "input and files need a CPU target (GLSL and HLSL have no standard input, arguments "
                              "or files) and can't be used in `## Host Functions`");
    }
    if (function == INVALID) return reject(parser, "unknown function or unsupported call");
    return bound_call(parser, function);
}

static size_t function_ref(Parser *parser, size_t index) {
    const MdFunction *function = &parser->source->functions[index];
    if (function->parameter_count == 1 && function->type == MD_TEXT &&
        parser->source->parameters[function->first_parameter].kind != MD_PARAM_KEYWORD) {
        MdType parameter = parser->source->variables[function->first_parameter].type;
        if (parameter == MD_INT || parameter == MD_FLOAT) {
            return push_expr(parser, (MdExpr){.kind = MD_INTEGER,
                .type = parameter == MD_FLOAT ? CALLABLE_FLOAT : CALLABLE_INT, .value.integer = (int64_t)index});
        }
    }
    return reject(parser, "a named callable must take one int or float and return str");
}

static size_t make_tuple(Parser *parser, const size_t *values, const MdType *items, size_t count, MdType type) {
    size_t fields[TUPLE_ITEMS_MAX], references[TUPLE_ITEMS_MAX];
    MdSource *source = parser->source;
    for (size_t i = 0; i < count; ++i) {
        if (callable(items[i])) return reject(parser, "a tuple item cannot be a named function");
        size_t box = values[i];
        if (items[i] <= MD_FLOAT) {
            box = convert_type(parser, box, optional_of(items[i]), "cannot store this tuple item");
            if (box == INVALID) return INVALID;
        }
        fields[i] = runtime_call(parser, TUPLE_FIELD, MD_TEXT, box, INVALID);
        if (fields[i] == INVALID) return INVALID;
        references[i] = temporary_ref(parser, fields[i]);
        if (references[i] == INVALID) return INVALID;
    }
    size_t result = count ? references[0] : string_literal(parser, "", 0);
    for (size_t i = 1; i < count && result != INVALID; ++i) {
        result = join_text(parser, result, references[i]);
    }
    for (size_t i = count; i > 0 && result != INVALID; --i) {
        result = bind(parser, references[i - 1], fields[i - 1], result);
    }
    if (result != INVALID) source->expressions[result].type = type;
    return result;
}

static size_t tuple_literal(Parser *parser, const size_t *values, size_t count) {
    MdType items[TUPLE_ITEMS_MAX], type;
    for (size_t i = 0; i < count; ++i) items[i] = parser->source->expressions[values[i]].type;
    if (!intern_tuple(parser, items, count, &type)) return INVALID;
    return make_tuple(parser, values, items, count, type);
}

static size_t tuple_tail(Parser *parser, size_t first, bool parentheses) {
    size_t values[TUPLE_ITEMS_MAX], count = 1;
    values[0] = first;
    do {
        if (!take(parser, ',')) return reject(parser, "expected a comma or closing parenthesis");
        if (parentheses && take(parser, ')')) break;
        if (!parentheses && code_end(parser)) break;
        if (count == TUPLE_ITEMS_MAX) return reject(parser, "tuple exceeds the 32 item limit");
        size_t value = expression(parser, 1);
        if (value == INVALID) return INVALID;
        values[count++] = value;
    } while (parentheses ? !take(parser, ')') : *skip_white(parser->next) == ',');
    return tuple_literal(parser, values, count);
}

static size_t parenthesized(Parser *parser) {
    size_t empty[TUPLE_ITEMS_MAX] = {0};
    if (take(parser, ')')) return tuple_literal(parser, empty, 0);
    size_t first = expression(parser, 1);
    if (first == INVALID || take(parser, ')')) return first;
    return tuple_tail(parser, first, true);
}

static size_t assignment_value(Parser *parser) {
    size_t value = expression(parser, 1);
    if (value == INVALID || *skip_white(parser->next) != ',') return value;
    return tuple_tail(parser, value, false);
}

static size_t tuple_item(Parser *parser, size_t value, int64_t index) {
    MdSource *source = parser->source;
    MdType type = source->expressions[value].type;
    if (!tuple_type(type)) return reject(parser, "subscript needs a fixed-size tuple");
    const MdTupleType *layout = tuple_layout(source, type);
    if (index < 0) index += (int64_t)layout->count;
    if (index < 0 || (uint64_t)index >= layout->count) return reject(parser, "tuple index is out of range");
    type = layout->items[index];
    size_t position = push_expr(parser, (MdExpr){.kind = MD_INTEGER, .type = MD_INT, .value.integer = index});
    if (position == INVALID) return INVALID;
    MdType box = type <= MD_FLOAT ? optional_of(type) : type;
    size_t result = runtime_call(parser, TUPLE_READ, box, value, position);
    return result == INVALID || type > MD_FLOAT ? result : unwrap_value(parser, result, box);
}

static size_t convert_tuple(Parser *parser, size_t value, MdType type, const char *message) {
    const MdTupleType *from = tuple_layout(parser->source, parser->source->expressions[value].type);
    const MdTupleType *to = tuple_layout(parser->source, type);
    if (from->count != to->count) return reject(parser, message);
    size_t reference = temporary_ref(parser, value);
    if (reference == INVALID) return INVALID;
    size_t values[TUPLE_ITEMS_MAX];
    for (size_t i = 0; i < to->count; ++i) {
        size_t item = tuple_item(parser, reference, (int64_t)i);
        if (item == INVALID) return INVALID;
        values[i] = convert_type(parser, item, to->items[i], message);
        if (values[i] == INVALID) return INVALID;
    }
    return bind(parser, reference, value, make_tuple(parser, values, to->items, to->count, type));
}

static size_t subscript(Parser *parser, size_t value) {
    bool negative = take(parser, '-');
    parser->next = skip_white(parser->next);
    if (!digit(*parser->next)) return reject(parser, "tuple index needs an integer literal");
    size_t position = read_integer(parser);
    if (position == INVALID) return INVALID;
    if (!take(parser, ']')) return reject(parser, "tuple index needs an integer literal and closing bracket");
    int64_t index = parser->source->expressions[position].value.integer;
    return tuple_item(parser, value, negative ? -index : index);
}

static size_t atom(Parser *parser, bool allow_not) {
    if (++parser->nodes > EXPRESSION_LIMIT) return reject(parser, "expression is too complex for the native compiler");
    parser->next = skip_white(parser->next);
    char ch = *parser->next;
    if (ch == '\'' || ch == '"') return read_string(parser);
    if (ch == 'f' && (parser->next[1] == '\'' || parser->next[1] == '"')) return read_interpolated(parser);
    if (digit(ch) || (ch == '.' && digit(parser->next[1]))) return read_number(parser);
    if (ch == '-' && digit(parser->next[1])) {
        char *end;
        errno = 0;
        intmax_t value = strtoimax(parser->next, &end, 10);
        const char *after = skip_white(end);
        if (errno == 0 && value == INT64_MIN && *end != '.' && *end != 'e' && *end != 'E' &&
            strncmp(after, "**", 2) != 0 &&
            (!parser->english || *after != '^')) return read_integer(parser);
    }
    if (take(parser, '(')) return parenthesized(parser);
    if (take(parser, '-')) {
        size_t value = expression(parser, 7);
        if (value == INVALID) return INVALID;
        value = narrow(parser, value);
        if (value == INVALID) return INVALID;
        MdType type = parser->source->expressions[value].type;
        if (!numeric(type)) return reject(parser, "negation needs a number");
        return push_expr(parser, (MdExpr){.kind = MD_NEGATE, .type = type, .value.operands.left = value});
    }
    if (allow_not && keyword(parser, "not")) {
        size_t value = expression(parser, 3);
        if (value == INVALID) return INVALID;
        value = narrow(parser, value);
        if (value == INVALID) return INVALID;
        if (parser->source->expressions[value].type != MD_BOOL) return reject(parser, "not needs a Boolean");
        return push_expr(parser, (MdExpr){.kind = MD_NOT, .type = MD_BOOL, .value.operands.left = value});
    }
    bool emphasis = parser->english && take(parser, '*');
    Word name = word_at(parser);
    if (!name.size) return reject(parser, "expected a number, Boolean, string, None or variable");
    if (emphasis && !take(parser, '*')) return reject(parser, "close the variable name with an asterisk");
    bool yes = same(name, "True") || (parser->english && !emphasis && same(name, "true"));
    if (yes || same(name, "False") || (parser->english && !emphasis && same(name, "false"))) {
        return push_expr(parser, (MdExpr){.kind = MD_BOOLEAN, .type = MD_BOOL, .value.boolean = yes});
    }
    if (same(name, "None")) return none_literal(parser);
    if (!emphasis && take(parser, '(')) return call_expression(parser, name);
    if (same(name, "_")) return reject(parser, "the unused name _ cannot be read");
    size_t index = variable(parser, name);
    if (index != INVALID) return variable_ref(parser, index);
    index = function_named(parser->source, name, parser->first_function);
    if (index != INVALID) return function_ref(parser, index);
    parser->next = name.text;
    return reject(parser, "unknown variable or unsupported expression");
}

typedef enum { ARITHMETIC, MATCH, ORDER, LOGICAL, IDENTITY } OperatorType;
typedef struct {
    const char *token;
    unsigned precedence;
    MdExprKind kind;
    OperatorType types;
} Operator;

static const Operator operators[] = {
    {"or", 1, MD_OR, LOGICAL}, {"and", 2, MD_AND, LOGICAL},
    {"is", 4, MD_EQUAL, IDENTITY},
    {"==", 4, MD_EQUAL, MATCH}, {"!=", 4, MD_NOT_EQUAL, MATCH},
    {"<=", 4, MD_LESS_EQUAL, ORDER}, {">=", 4, MD_GREATER_EQUAL, ORDER},
    {"<", 4, MD_LESS, ORDER}, {">", 4, MD_GREATER, ORDER},
    {"+", 5, MD_ADD, ARITHMETIC}, {"-", 5, MD_SUBTRACT, ARITHMETIC},
    {"//", 6, MD_FLOOR_DIVIDE, ARITHMETIC}, {"/", 6, MD_DIVIDE, ARITHMETIC},
    {"%", 6, MD_MODULO, ARITHMETIC},
    {"**", 8, MD_POWER, ARITHMETIC},
    {"*", 6, MD_MULTIPLY, ARITHMETIC}
};

static const Operator english_operators[] = {
    {"=", 4, MD_EQUAL, MATCH}, {"≠", 4, MD_NOT_EQUAL, MATCH},
    {"≤", 4, MD_LESS_EQUAL, ORDER}, {"≥", 4, MD_GREATER_EQUAL, ORDER},
    {"×", 6, MD_MULTIPLY, ARITHMETIC}, {"mod", 6, MD_MODULO, ARITHMETIC},
    {"^", 8, MD_POWER, ARITHMETIC}
};

static const Operator *operator_at(const char *text) {
    for (size_t i = 0; i < sizeof(operators) / sizeof(*operators); ++i) {
        const Operator *op = &operators[i];
        size_t length = strlen(op->token);
        if (strncmp(text, op->token, length) == 0 &&
            ((op->types != LOGICAL && op->types != IDENTITY) || !name_part(text[length]))) return op;
    }
    return NULL;
}

static size_t binary(Parser *parser, size_t left, const Operator *operator, size_t right) {
    if (operator->types != IDENTITY) {
        left = narrow(parser, left);
        right = narrow(parser, right);
        if (left == INVALID || right == INVALID) return INVALID;
    }
    const MdExpr *items = parser->source->expressions;
    MdType type = items[left].type;
    MdType other = items[right].type;
    if (operator->types == IDENTITY) {
        if (!((type == NONE_TYPE && (other == NONE_TYPE || optional(other))) ||
              (other == NONE_TYPE && optional(type)))) {
            return reject(parser, "is and is not compare an optional value with None");
        }
        return push_expr(parser, (MdExpr){.kind = operator->kind, .type = MD_BOOL,
                                         .value.operands = {left, right}});
    }
    if (type == NONE_TYPE || other == NONE_TYPE || optional(type) || optional(other)) {
        return reject(parser, "use is None, is not None, or unwrap with optional values");
    }
    if (tuple_type(type) || tuple_type(other)) return reject(parser, "operators on entire tuples are unsupported");
    if (type == MD_TEXT) {
        if (operator->kind == MD_ADD && other == MD_TEXT) {
            return push_expr(parser, (MdExpr){.kind = MD_CONCAT, .type = MD_TEXT, .value.operands = {left, right}});
        }
        if (operator->kind == MD_MULTIPLY && other == MD_INT) {
            return push_expr(parser, (MdExpr){.kind = MD_REPEAT, .type = MD_TEXT, .value.operands = {left, right}});
        }
    }
    if (operator->types == LOGICAL) {
        if (type != MD_BOOL || other != MD_BOOL) return reject(parser, "logical operators need Booleans");
    } else if (operator->types == MATCH) {
        if (type != other && !(numeric(type) && numeric(other))) {
            return reject(parser, "comparison operands must have the same scalar type or both be numbers");
        }
    } else if (!numeric(type) || !numeric(other)) {
        return reject(parser, "this operator needs two numbers in the native compiler");
    }
    MdType result = MD_INT;
    if ((numeric(type) && numeric(other) && (type == MD_FLOAT || other == MD_FLOAT)) ||
        operator->kind == MD_DIVIDE) {
        if (operator->kind == MD_POWER) return reject(parser, "floating-point powers are not supported yet");
        result = MD_FLOAT;
        left = convert_type(parser, left, MD_FLOAT, "expected a number");
        right = convert_type(parser, right, MD_FLOAT, "expected a number");
        if (left == INVALID || right == INVALID) return INVALID;
    }
    return push_expr(parser, (MdExpr){.kind = operator->kind,
        .type = operator->types == ARITHMETIC ? result : MD_BOOL, .value.operands = {left, right}});
}

static const Operator *next_operator(Parser *parser) {
    parser->next = skip_white(parser->next);
    const Operator *op = operator_at(parser->next);
    if (op || !parser->english) return op;
    for (size_t i = 0; i < sizeof(english_operators) / sizeof(*english_operators); ++i) {
        const Operator *candidate = &english_operators[i];
        size_t length = strlen(candidate->token);
        if (strncmp(parser->next, candidate->token, length) == 0 &&
            (strcmp(candidate->token, "mod") != 0 || !name_part(parser->next[length]))) {
            return candidate;
        }
    }
    return NULL;
}

static bool comparison_operator(const Operator *op) {
    return op && (op->types == MATCH || op->types == ORDER || op->types == IDENTITY);
}

static bool assume_presence(Parser *parser, size_t condition, bool truth) {
    const MdExpr *items = parser->source->expressions;
    const MdExpr *expr = &items[condition];
    if (expr->kind == MD_NOT) return assume_presence(parser, expr->value.operands.left, !truth);
    if ((expr->kind == MD_AND && truth) || (expr->kind == MD_OR && !truth)) {
        return assume_presence(parser, expr->value.operands.left, truth) &&
               assume_presence(parser, expr->value.operands.right, truth);
    }
    if ((expr->kind == MD_NOT_EQUAL && truth) || (expr->kind == MD_EQUAL && !truth)) {
        const MdExpr *checked = &items[expr->value.operands.left];
        const MdExpr *other = &items[expr->value.operands.right];
        if (checked->type == NONE_TYPE) {
            const MdExpr *swap = checked;
            checked = other;
            other = swap;
        }
        if (other->type == NONE_TYPE && checked->kind == MD_VARIABLE && optional(checked->type)) {
            return mark_present(parser, checked->value.variable);
        }
    }
    return true;
}

static size_t new_temporary(Parser *parser, size_t initializer) {
    char name[48];
    int size = snprintf(name, sizeof(name), "0_%zu", parser->source->variable_count);
    if (size < 0 || (size_t)size >= sizeof(name)) return reject(parser, "too many variables");
    MdType type = parser->source->expressions[initializer].type;
    return new_variable(parser, (Word){name, (size_t)size}, type);
}

static size_t temporary_ref(Parser *parser, size_t initializer) {
    size_t index = new_temporary(parser, initializer);
    return index == INVALID ? INVALID : variable_ref(parser, index);
}

static size_t bind(Parser *parser, size_t reference, size_t initializer, size_t body) {
    if (body == INVALID) return INVALID;
    const MdExpr *items = parser->source->expressions;
    return push_expr(parser, (MdExpr){.kind = MD_BIND, .type = items[body].type,
        .value.binding = {items[reference].value.variable, initializer, body}});
}

static size_t comparison(Parser *parser, size_t left, const Operator *op, bool saved_left) {
    parser->next += strlen(op->token);
    static const Operator is_not = {"is", 4, MD_NOT_EQUAL, IDENTITY};
    if (op->types == IDENTITY && keyword(parser, "not")) op = &is_not;
    size_t right = expression(parser, op->precedence + 1);
    if (right == INVALID) return INVALID;
    const Operator *next = next_operator(parser);
    if (!comparison_operator(next)) return binary(parser, left, op, right);

    if (op->types != IDENTITY && next->types != IDENTITY) {
        left = narrow(parser, left);
        right = narrow(parser, right);
        if (left == INVALID || right == INVALID) return INVALID;
    }
    size_t first = saved_left ? left : temporary_ref(parser, left);
    size_t middle = temporary_ref(parser, right);
    if (first == INVALID || middle == INVALID) return INVALID;
    size_t head = binary(parser, first, op, middle);
    if (head == INVALID) return INVALID;
    size_t tail = comparison(parser, middle, next, true);
    if (tail == INVALID) return INVALID;
    size_t both = push_expr(parser, (MdExpr){.kind = MD_AND, .type = MD_BOOL, .value.operands = {head, tail}});
    size_t result = bind(parser, middle, right, both);
    return saved_left ? result : bind(parser, first, left, result);
}

static size_t expression(Parser *parser, unsigned precedence) {
    size_t left = atom(parser, precedence <= 3);
    while (left != INVALID && take(parser, '[')) left = subscript(parser, left);
    while (left != INVALID) {
        const Operator *op = next_operator(parser);
        if (!op || op->precedence < precedence) break;
        if (comparison_operator(op)) {
            left = comparison(parser, left, op, false);
            continue;
        }
        parser->next += strlen(op->token);
        size_t right;
        if (op->types == LOGICAL) {
            Presence saved;
            if (!save_presence(parser, &saved)) return INVALID;
            right = INVALID;
            if (assume_presence(parser, left, op->kind == MD_AND)) {
                right = expression(parser, op->precedence + 1);
                if (right != INVALID) right = narrow(parser, right);
            }
            restore_presence(parser, saved);
        } else {
            right = expression(parser, op->precedence + (op->kind != MD_POWER));
        }
        if (right == INVALID) return INVALID;
        left = binary(parser, left, op, right);
    }
    return left;
}

static bool end_statement(Parser *parser) {
    if (parser->english && !take(parser, '.')) {
        reject(parser, "end this English step with a period");
        return false;
    }
    parser->next = skip_white(parser->next);
    if (*parser->next && (parser->english || *parser->next != '#')) {
        reject(parser, "unexpected text after the statement");
        return false;
    }
    return true;
}

static bool append_statement(Parser *parser, MdStatement statement) {
    MdSource *source = parser->source;
    MdStatement *items = reserve(source->statements, source->statement_count,
                                 &source->statement_capacity, sizeof(*items));
    if (!items) {
        reject(parser, "out of memory");
        return false;
    }
    source->statements = items;
    statement.next = source->statement_count + 1;
    items[source->statement_count++] = statement;
    return true;
}

static size_t declare_temporary(Parser *parser, size_t value) {
    size_t index = new_temporary(parser, value);
    if (index == INVALID) return INVALID;
    return append_statement(parser, (MdStatement){.kind = MD_DECLARE, .line = parser->line,
                            .value.assignment = {index, value}}) ? index : INVALID;
}

static bool print_statement(Parser *parser, bool empty) {
    Arguments arguments = {INVALID, INVALID, 0};
    if (!empty && !argument_list(parser, &arguments, !parser->english)) return false;
    MdSource *source = parser->source;
    for (size_t arg = arguments.first; arg != INVALID; arg = source->arguments[arg].next) {
        size_t value = source->arguments[arg].expression;
        MdType type = source->expressions[value].type;
        if (callable(type) || tuple_type(type)) {
            reject(parser, "print scalar values or individual tuple items");
            return false;
        }
        if (type == NONE_TYPE || optional(type)) {
            value = as_text(parser, value);
            if (value == INVALID) return false;
            source->arguments[arg].expression = value;
        }
    }
    if (!end_statement(parser)) return false;
    return append_statement(parser, (MdStatement){.kind = MD_PRINT, .line = parser->line,
                    .value.first_argument = arguments.first});
}

static bool reserved(Word name) {
    static const char *const words[] = {
        "False", "None", "True", "and", "as", "assert", "async", "await", "break",
        "class", "continue", "def", "del", "elif", "else", "except", "finally",
        "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal",
        "not", "or", "pass", "raise", "return", "try", "while", "with", "yield"
    };
    for (size_t i = 0; i < sizeof(words) / sizeof(*words); ++i) {
        if (same(name, words[i])) return true;
    }
    return false;
}

static bool declared_type(Parser *parser, MdType *type);

static bool store_assignment(Parser *parser, Word name, const Operator *update, const MdType *annotation,
                             size_t value) {
    MdSource *source = parser->source;
    size_t index = variable(parser, name);
    if (index < source->constant_count) {
        parser->next = name.text;
        reject(parser, "cannot assign to a constant");
        return false;
    }
    if (annotation && index != INVALID) {
        parser->next = name.text;
        reject(parser, "variable already defined; assign without a type annotation");
        return false;
    }
    if (!annotation && index == INVALID) {
        value = narrow(parser, value);
        if (value == INVALID) return false;
    }
    if (update) {
        if (index == INVALID) {
            reject(parser, "update needs an existing variable");
            return false;
        }
        size_t left = push_expr(parser, (MdExpr){.kind = MD_VARIABLE, .type = source->variables[index].type,
                                                .value.variable = index});
        if (left == INVALID) return false;
        value = binary(parser, left, update, value);
        if (value == INVALID) return false;
    }
    bool present = false;
    if (annotation || index != INVALID) {
        MdType expected = annotation ? *annotation : source->variables[index].type;
        const MdExpr *expr = &source->expressions[value];
        present = optional(expected) && (expr->type <= MD_FLOAT || known_present(parser, expr));
        parser->next = name.text;
        value = convert_type(parser, value, expected, annotation ? "assignment does not match the annotated variable type"
                                                                  : "assignment changes the type of the variable");
        if (value == INVALID) return false;
    }
    MdType type = annotation ? *annotation : source->expressions[value].type;
    MdStatementKind kind = MD_ASSIGN;
    if (index == INVALID) {
        if (!(name.text[0] == '_' || (name.text[0] >= 'a' && name.text[0] <= 'z')) ||
            function_named(source, name, parser->first_function) != INVALID) {
            parser->next = name.text;
            reject(parser, "a variable needs a lowercase name that is distinct from function names");
            return false;
        }
        index = declare(parser, name, type);
        if (index == INVALID) return false;
        kind = MD_DECLARE;
    }
    forget_presence(&parser->scope->present, index);
    if (present && !mark_present(parser, index)) return false;
    return append_statement(parser, (MdStatement){.kind = kind, .line = parser->line,
                    .value.assignment = {index, value}});
}

static bool assignment(Parser *parser, Word name, const Operator *update, const MdType *annotation) {
    size_t value = parser->english || update ? expression(parser, 1) : assignment_value(parser);
    return value != INVALID && end_statement(parser) && store_assignment(parser, name, update, annotation, value);
}

static size_t unpack_target(Parser *parser, Word names[TUPLE_ITEMS_MAX]) {
    const char *start = parser->next;
    bool parentheses = take(parser, '(');
    Word first = word_at(parser);
    if (first.size && !reserved(first) && take(parser, ',')) {
        size_t count = 1;
        names[0] = first;
        do {
            Word name = word_at(parser);
            if (!name.size) break;
            if (count == TUPLE_ITEMS_MAX || reserved(name)) {
                parser->next = start;
                return 0;
            }
            names[count++] = name;
        } while (take(parser, ','));
        if ((!parentheses || take(parser, ')')) && take(parser, '=')) return count;
    }
    parser->next = start;
    return 0;
}

static bool unpack_assignment(Parser *parser, const Word *names, size_t count) {
    size_t value = assignment_value(parser);
    if (value == INVALID || !end_statement(parser)) return false;
    MdType type = parser->source->expressions[value].type;
    if (!tuple_type(type) || count != tuple_layout(parser->source, type)->count) {
        reject(parser, "unpacking needs a fixed-size tuple with the same number of items");
        return false;
    }
    size_t temporary = declare_temporary(parser, value);
    if (temporary == INVALID) return false;
    size_t reference = variable_ref(parser, temporary);
    if (reference == INVALID) return false;
    for (size_t i = 0; i < count; ++i) {
        size_t item = tuple_item(parser, reference, (int64_t)i);
        if (item == INVALID || !store_assignment(parser, names[i], NULL, NULL, item)) return false;
    }
    return true;
}

static bool code_line(Parser *parser) {
    const char *start = parser->next;
    Word names[TUPLE_ITEMS_MAX];
    size_t count = unpack_target(parser, names);
    if (count) return unpack_assignment(parser, names, count);
    Word name = word_at(parser);
    if (same(name, "print") && take(parser, '(')) return print_statement(parser, take(parser, ')'));
    if (name.size && !reserved(name)) {
        if (take(parser, '(')) {
            size_t value = call_expression(parser, name);
            return value != INVALID && end_statement(parser) && declare_temporary(parser, value) != INVALID;
        }
        if (take(parser, '=')) return assignment(parser, name, NULL, NULL);
        if (take(parser, ':')) {
            MdType annotated;
            if (!declared_type(parser, &annotated)) return false;
            if (!take(parser, '=')) {
                reject(parser, "an annotated variable needs an initialization value");
                return false;
            }
            return assignment(parser, name, NULL, &annotated);
        }
        const Operator *op = operator_at(parser->next);
        if (op && op->types == ARITHMETIC && parser->next[strlen(op->token)] == '=') {
            parser->next += strlen(op->token) + 1;
            return assignment(parser, name, op, NULL);
        }
    }
    parser->next = start;
    reject(parser, "unsupported statement; expected an assignment, call, or supported control flow");
    return false;
}

static bool english_line(Parser *parser) {
    if (keyword(parser, "print")) {
        const char *start = parser->next;
        if (keyword(parser, "an") && keyword(parser, "empty") && keyword(parser, "line")) {
            return print_statement(parser, true);
        }
        parser->next = start;
        return print_statement(parser, false);
    }
    bool let = keyword(parser, "let");
    if (let || keyword(parser, "set")) {
        if (take(parser, '*')) {
            Word name = word_at(parser);
            if (name.size && !reserved(name) && take(parser, '*') && keyword(parser, let ? "be" : "to")) {
                return assignment(parser, name, NULL, NULL);
            }
        }
        reject(parser, "write Let *name* be a value or Set *name* to a value");
        return false;
    }
    bool increase = keyword(parser, "increase");
    if (increase || keyword(parser, "decrease")) {
        if (take(parser, '*')) {
            Word name = word_at(parser);
            if (name.size && take(parser, '*') && keyword(parser, "by")) {
                return assignment(parser, name, operator_at(increase ? "+" : "-"), NULL);
            }
        }
        reject(parser, "write Increase *name* by a value or Decrease *name* by a value");
        return false;
    }
    reject(parser, "unsupported English step; the native compiler accepts Let, Set and Print");
    return false;
}

typedef struct {
    char *text;
    size_t number, indent, start, fence;
    bool english, host_only;
} InputLine;

typedef struct {
    InputLine *items;
    size_t count, capacity;
} Lines;

typedef struct {
    MdSource *source;
    const Diagnostics *diagnostics;
    const InputLine *lines;
    size_t cursor, end, function, loops, first_function;
    Scope scope;
} Routine;

static bool remember(Lines *lines, const Diagnostics *diagnostics, const char *text, size_t number,
                     size_t indent, size_t start, size_t fence, bool english, bool host_only) {
    InputLine *items = reserve(lines->items, lines->count, &lines->capacity, sizeof(*items));
    if (!items) return error_at(diagnostics, number, 1, "out of memory");
    lines->items = items;
    char *copy = copy_word((Word){text, strlen(text)});
    if (!copy) return error_at(diagnostics, number, 1, "out of memory");
    items[lines->count++] = (InputLine){copy, number, indent, start, fence, english, host_only};
    return true;
}

static void free_lines(Lines *lines) {
    for (size_t i = 0; i < lines->count; ++i) free(lines->items[i].text);
    free(lines->items);
}

static Parser line_parser(Routine *routine, const InputLine *line) {
    return (Parser){.source = routine->source, .scope = &routine->scope, .diagnostics = routine->diagnostics,
                    .line_start = line->text, .next = line->text + line->start,
                    .line = line->number, .english = line->english, .first_function = routine->first_function};
}

static bool callable_type(Parser *parser, MdType *type) {
    if (take(parser, '[') && take(parser, '[')) {
        Word parameter = word_at(parser);
        if ((same(parameter, "int") || same(parameter, "float")) && take(parser, ']') &&
            take(parser, ',') && keyword(parser, "str") && take(parser, ']')) {
            *type = same(parameter, "int") ? CALLABLE_INT : CALLABLE_FLOAT;
            return true;
        }
    }
    reject(parser, "supported callable types are Callable[[int], str] and Callable[[float], str]");
    return false;
}

static bool scalar_type(Word word, MdType *type) {
    if (same(word, "int")) *type = MD_INT;
    else if (same(word, "float")) *type = MD_FLOAT;
    else if (same(word, "bool")) *type = MD_BOOL;
    else if (same(word, "str")) *type = MD_TEXT;
    else return false;
    return true;
}

static bool read_type(Parser *parser, MdType *type, unsigned depth) {
    if (depth >= BLOCK_LIMIT) {
        reject(parser, "type annotation is too deeply nested");
        return false;
    }
    Word word = word_at(parser);
    if (same(word, "Callable")) return callable_type(parser, type);
    if (same(word, "tuple") && take(parser, '[')) {
        MdType items[TUPLE_ITEMS_MAX] = {0};
        size_t count = 0;
        if (take(parser, '(')) {
            if (take(parser, ')') && take(parser, ']')) return intern_tuple(parser, items, 0, type);
            reject(parser, "use tuple[()] for the empty tuple type");
            return false;
        }
        for (;;) {
            if (count == TUPLE_ITEMS_MAX) {
                reject(parser, "tuple exceeds the 32 item limit");
                return false;
            }
            if (!read_type(parser, &items[count], depth + 1)) return false;
            if (callable(items[count])) {
                reject(parser, "a tuple item cannot be a named function");
                return false;
            }
            ++count;
            if (take(parser, ']')) return intern_tuple(parser, items, count, type);
            if (!take(parser, ',')) {
                reject(parser, "expected a comma or closing tuple type bracket");
                return false;
            }
            if (take(parser, ']')) return intern_tuple(parser, items, count, type);
        }
    }
    if (scalar_type(word, type)) {
        if (!take(parser, '|')) return true;
        if (keyword(parser, "None")) {
            *type = optional_of(*type);
            return true;
        }
    } else if (same(word, "None")) {
        if (!take(parser, '|')) {
            *type = NONE_TYPE;
            return true;
        }
        if (scalar_type(word_at(parser), type)) {
            *type = optional_of(*type);
            return true;
        }
    }
    reject(parser, "expected a scalar type, None, or a scalar type joined with | None");
    return false;
}

static bool declared_type(Parser *parser, MdType *type) {
    return read_type(parser, type, 0);
}

static bool uppercase_name(Word name) {
    if (!name.size || name.text[0] < 'A' || name.text[0] > 'Z') return false;
    for (size_t i = 1; i < name.size; ++i) {
        char ch = name.text[i];
        if (!(ch >= 'A' && ch <= 'Z') && !digit(ch) && ch != '_') return false;
    }
    return true;
}

static bool constant_expression(const MdSource *source, size_t first) {
    for (size_t i = first; i < source->expression_count; ++i) {
        switch (source->expressions[i].kind) {
        case MD_INTEGER: case MD_FLOAT_LITERAL: case MD_BOOLEAN: case MD_STRING: case MD_VARIABLE:
        case MD_NEGATE: case MD_ADD: case MD_SUBTRACT: case MD_MULTIPLY:
        case MD_FLOOR_DIVIDE: case MD_DIVIDE: case MD_MODULO: case MD_POWER:
        case MD_CONCAT: case MD_REPEAT: case MD_TO_FLOAT:
            break;
        case MD_TO_TEXT:
            if (!optional(source->expressions[i].type)) return false;
            break;
        default: return false;
        }
    }
    return true;
}

static bool constant_declaration(Routine *routine, const InputLine *line) {
    Parser parser = line_parser(routine, line);
    MdSource *source = routine->source;
    Word name = word_at(&parser);
    if (!uppercase_name(name) || variable(&parser, name) != INVALID || !take(&parser, ':')) {
        reject(&parser, "constant needs a unique UPPER_CASE name and a type");
        return false;
    }
    MdType type;
    if (!declared_type(&parser, &type)) return false;
    if (!take(&parser, '=')) {
        reject(&parser, "constant needs a value after =");
        return false;
    }
    size_t first = source->expression_count;
    size_t value = expression(&parser, 1);
    if (value == INVALID || !end_statement(&parser)) return false;
    value = convert_type(&parser, value, type, "constant value does not match the declared type");
    if (value == INVALID) return false;
    if (!constant_expression(source, first)) {
        reject(&parser, "constant needs a value of the declared type built from literals or earlier constants");
        return false;
    }
    size_t index = declare(&parser, name, type);
    if (index == INVALID) return false;
    return append_statement(&parser, (MdStatement){.kind = MD_DECLARE, .line = parser.line,
                             .value.assignment = {index, value}});
}

static bool block_header(Parser *parser) {
    if (take(parser, ':')) {
        if (!parser->english) return end_statement(parser);
        if (!*skip_white(parser->next)) return true;
        reject(parser, "put the nested steps on the lines below the colon");
        return false;
    }
    reject(parser, "expected a colon before the block");
    return false;
}

static bool append_function(Parser *parser, Word name, MdType type, size_t first, bool host_only) {
    MdSource *source = parser->source;
    MdFunction *items = reserve(source->functions, source->function_count,
                                &source->function_capacity, sizeof(*items));
    if (!items) {
        reject(parser, "out of memory");
        return false;
    }
    source->functions = items;
    char *identifier = copy_word(name);
    if (!identifier) {
        reject(parser, "out of memory");
        return false;
    }
    items[source->function_count++] = (MdFunction){.name = identifier, .type = type,
                            .first_parameter = first, .parameter_count = source->variable_count - first,
                            .line = parser->line, .host_only = host_only};
    return true;
}

static bool default_literal(const MdSource *source, size_t value) {
    const MdExpr *expr = &source->expressions[value];
    if (expr->kind == MD_NEGATE) {
        MdExprKind inner = source->expressions[expr->value.operands.left].kind;
        return inner == MD_INTEGER || inner == MD_FLOAT_LITERAL;
    }
    return expr->kind == MD_INTEGER || expr->kind == MD_FLOAT_LITERAL ||
           expr->kind == MD_BOOLEAN || expr->kind == MD_STRING;
}

static bool signature(Routine *routine, const InputLine *line) {
    Parser parser = line_parser(routine, line);
    MdSource *source = routine->source;
    if (!keyword(&parser, "def")) {
        reject(&parser, "only function definitions go in Functions");
        return false;
    }
    Word name = word_at(&parser);
    if (!name.size || reserved(name) || same(name, "print") || same(name, "range") || same(name, "len") ||
        function_named(source, name, routine->first_function) != INVALID || !take(&parser, '(')) {
        reject(&parser, "function needs a unique name and a parameter list");
        return false;
    }
    size_t first = source->variable_count;
    size_t keyword_start = INVALID;
    bool positional_marker = false, positional_default = false;
    routine->scope.count = source->constant_count;
    while (!take(&parser, ')')) {
        if (take(&parser, '/')) {
            if (source->variable_count == first || positional_marker || keyword_start != INVALID) {
                reject(&parser, "the / marker follows positional-only parameters");
                return false;
            }
            positional_marker = true;
            for (size_t i = first; i < source->variable_count; ++i) source->parameters[i].kind = MD_PARAM_POSITIONAL;
        } else if (take(&parser, '*')) {
            if (keyword_start != INVALID || !take(&parser, ',')) {
                reject(&parser, "use a bare *, before keyword-only parameters");
                return false;
            }
            keyword_start = source->variable_count;
            continue;
        } else {
            Word parameter = word_at(&parser);
            if (!parameter.size || reserved(parameter) || variable(&parser, parameter) != INVALID ||
                !take(&parser, ':')) {
                reject(&parser, "parameter needs a unique name and a type");
                return false;
            }
            MdType type;
            if (!declared_type(&parser, &type)) return false;
            size_t fallback = INVALID;
            if (take(&parser, '=')) {
                fallback = expression(&parser, 1);
                if (fallback == INVALID) return false;
                if (!default_literal(source, fallback)) {
                    reject(&parser, "parameter defaults must be scalar literals or None");
                    return false;
                }
                fallback = convert_type(&parser, fallback, type, "default value does not match the parameter type");
                if (fallback == INVALID) return false;
            }
            if (keyword_start == INVALID) {
                if (positional_default && fallback == INVALID) {
                    reject(&parser, "required positional parameter follows a default");
                    return false;
                }
                positional_default |= fallback != INVALID;
            }
            size_t index = declare(&parser, parameter, type);
            if (index == INVALID) return false;
            source->parameters[index] = (MdParameter){fallback,
                keyword_start == INVALID ? MD_PARAM_EITHER : MD_PARAM_KEYWORD};
        }
        if (!take(&parser, ',')) {
            if (take(&parser, ')')) break;
            reject(&parser, "expected another parameter or closing parenthesis");
            return false;
        }
    }
    if (keyword_start == source->variable_count) {
        reject(&parser, "the * marker needs a keyword-only parameter");
        return false;
    }
    parser.next = skip_white(parser.next);
    if (strncmp(parser.next, "->", 2) != 0) {
        reject(&parser, "function needs a return type after ->");
        return false;
    }
    parser.next += 2;
    MdType type;
    return declared_type(&parser, &type) && block_header(&parser) &&
           append_function(&parser, name, type, first, line->host_only);
}

static bool parse_block(Routine *routine, size_t indent, unsigned depth, MdBlock *result, bool *returns);

static bool child_block(Routine *routine, const InputLine *parent, Parser *parser,
                        unsigned depth, MdBlock *result, bool *returns) {
    if (depth >= BLOCK_LIMIT || routine->cursor == routine->end ||
        routine->lines[routine->cursor].indent <= parent->indent ||
        routine->lines[routine->cursor].fence != parent->fence) {
        reject(parser, depth >= BLOCK_LIMIT ? "blocks are nested too deeply" : "expected an indented block");
        return false;
    }
    size_t saved = routine->scope.count;
    bool ok = parse_block(routine, routine->lines[routine->cursor].indent, depth + 1, result, returns);
    routine->scope.count = saved;
    return ok;
}

static size_t condition(Parser *parser) {
    size_t value = expression(parser, 1);
    if (value == INVALID) return INVALID;
    value = narrow(parser, value);
    if (value == INVALID) return INVALID;
    if (parser->source->expressions[value].type != MD_BOOL) {
        return reject(parser, "a condition must be Boolean; compare the value explicitly");
    }
    return block_header(parser) ? value : INVALID;
}

static bool if_statement(Routine *routine, const InputLine *line, Parser *parser, unsigned depth, bool *returns);

static bool parse_alternate(Routine *routine, const InputLine *line, unsigned depth, MdBlock *alternate,
                            bool *returns) {
    if (routine->cursor < routine->end) {
        const InputLine *next = &routine->lines[routine->cursor];
        if (next->indent == line->indent && next->fence == line->fence) {
            Parser next_parser = line_parser(routine, next);
            bool alternate_condition, otherwise;
            if (next->english) {
                otherwise = keyword(&next_parser, "otherwise");
                alternate_condition = otherwise && take(&next_parser, ',') && keyword(&next_parser, "if");
            } else {
                alternate_condition = keyword(&next_parser, "elif");
                otherwise = !alternate_condition && keyword(&next_parser, "else");
            }
            if (alternate_condition) {
                if (depth >= BLOCK_LIMIT) {
                    reject(&next_parser, "blocks are nested too deeply");
                    return false;
                }
                ++routine->cursor;
                alternate->first = routine->source->statement_count;
                if (!if_statement(routine, next, &next_parser, depth + 1, returns)) return false;
                alternate->past = routine->source->statement_count;
            } else if (otherwise) {
                ++routine->cursor;
                if (!block_header(&next_parser) ||
                    !child_block(routine, next, &next_parser, depth, alternate, returns)) return false;
            }
        }
    }
    return true;
}

static bool if_statement(Routine *routine, const InputLine *line, Parser *parser,
                         unsigned depth, bool *returns) {
    size_t value = condition(parser);
    if (value == INVALID) return false;
    MdSource *source = routine->source;
    size_t index = source->statement_count;
    size_t outer_variables = source->variable_count;
    if (!append_statement(parser, (MdStatement){.kind = MD_IF, .line = parser->line})) return false;
    MdBlock body = {0}, alternate = {0};
    bool first_returns = false, other_returns = false;
    Presence before;
    if (!save_presence(parser, &before)) return false;
    bool ok = assume_presence(parser, value, true) && child_block(routine, line, parser, depth, &body, &first_returns);
    Presence on_true = routine->scope.present;
    routine->scope.present = before;
    if (ok) {
        ok = assume_presence(parser, value, false) && parse_alternate(routine, line, depth, &alternate, &other_returns);
    }
    if (ok && other_returns && !first_returns) {
        Presence on_false = routine->scope.present;
        routine->scope.present = on_true;
        on_true = on_false;
    }
    if (ok) {
        Presence *present = &routine->scope.present;
        for (size_t i = 0; i < present->count;) {
            size_t variable = present->items[i];
            if (variable >= outer_variables ||
                (!first_returns && !other_returns && presence_index(&on_true, variable) == INVALID)) {
                present->items[i] = present->items[--present->count];
            } else ++i;
        }
    }
    free(on_true.items);
    if (!ok) return false;
    source->statements[index].value.branch.condition = value;
    source->statements[index].value.branch.body = body;
    source->statements[index].value.branch.alternate = alternate;
    source->statements[index].next = source->statement_count;
    *returns = first_returns && other_returns;
    return true;
}

/* A loop body may change which presence checks remain true on its next iteration. */
static void invalidate_loop_assignments(Routine *routine, const InputLine *loop) {
    Presence *present = &routine->scope.present;
    for (size_t i = routine->cursor; i < routine->end && present->count; ++i) {
        const InputLine *line = &routine->lines[i];
        if (line->indent <= loop->indent || line->fence != loop->fence) break;
        Parser parser = line_parser(routine, line);
        if (line->english) {
            if (!keyword(&parser, "let") && !keyword(&parser, "set") &&
                !keyword(&parser, "increase") && !keyword(&parser, "decrease")) continue;
            take(&parser, '*');
        } else {
            Word names[TUPLE_ITEMS_MAX];
            size_t count = unpack_target(&parser, names);
            if (count) {
                for (size_t j = 0; j < count; ++j) forget_presence(present, variable(&parser, names[j]));
                continue;
            }
        }
        Word name = word_at(&parser);
        if (name.size) forget_presence(present, variable(&parser, name));
    }
}

static bool loop_body(Routine *routine, const InputLine *line, Parser *parser, unsigned depth,
                      size_t condition, MdBlock *body) {
    Presence before;
    if (!save_presence(parser, &before)) return false;
    ++routine->loops;
    bool unused;
    bool ok = (condition == INVALID || assume_presence(parser, condition, true)) &&
              child_block(routine, line, parser, depth, body, &unused);
    --routine->loops;
    restore_presence(parser, before);
    return ok;
}

static bool while_statement(Routine *routine, const InputLine *line, Parser *parser, unsigned depth) {
    invalidate_loop_assignments(routine, line);
    size_t value = condition(parser);
    if (value == INVALID) return false;
    MdSource *source = routine->source;
    size_t index = source->statement_count;
    if (!append_statement(parser, (MdStatement){.kind = MD_WHILE, .line = parser->line})) return false;
    MdBlock body;
    if (!loop_body(routine, line, parser, depth, value, &body)) return false;
    source->statements[index].value.branch.condition = value;
    source->statements[index].value.branch.body = body;
    source->statements[index].next = source->statement_count;
    return true;
}

static bool parallel_arguments(Parser *parser, MdParallelSum *sum) {
    MdSource *source = parser->source;
    size_t count = 0, values[3];
    sum->threads = INVALID;
    while (!take(parser, ')')) {
        const char *position = parser->next;
        if (keyword(parser, "threads") && take(parser, '=')) {
            if (count == 0) goto invalid;
            size_t threads = expression(parser, 1);
            if (threads == INVALID) return false;
            if (source->expressions[threads].type != MD_INT) {
                reject(parser, "parallel_range threads must be an integer");
                return false;
            }
            if (source->expressions[threads].kind == MD_INTEGER &&
                source->expressions[threads].value.integer == 0) {
                reject(parser, "parallel_range threads must be positive");
                return false;
            }
            sum->threads = threads;
            take(parser, ',');
            if (!take(parser, ')')) goto invalid;
            break;
        }
        parser->next = position;
        if (count == 3) goto invalid;
        size_t value = expression(parser, 1);
        if (value == INVALID) return false;
        if (source->expressions[value].type != MD_INT) {
            reject(parser, "parallel_range bounds must be integers");
            return false;
        }
        values[count++] = value;
        if (take(parser, ')')) break;
        if (!take(parser, ',')) goto invalid;
    }
    if (count == 0) goto invalid;
    sum->start = count > 1 ? values[0] :
        push_expr(parser, (MdExpr){.kind = MD_INTEGER, .type = MD_INT, .value.integer = 0});
    sum->stop = count > 1 ? values[1] : values[0];
    sum->step = count == 3 ? values[2] :
        push_expr(parser, (MdExpr){.kind = MD_INTEGER, .type = MD_INT, .value.integer = 1});
    if (sum->start == INVALID || sum->step == INVALID) return false;
    if (source->expressions[sum->step].kind == MD_INTEGER && source->expressions[sum->step].value.integer == 0) {
        reject(parser, "range step cannot be zero");
        return false;
    }
    return true;

invalid:
    reject(parser, "parallel_range takes one to three range arguments and an optional final threads= expression");
    return false;
}

static bool parallel_term(Parser *parser, MdParallelSum *sum) {
    MdSource *source = parser->source;
    Word name = word_at(parser);
    sum->accumulator = variable(parser, name);
    if (sum->accumulator == INVALID || sum->accumulator == sum->variable ||
        sum->accumulator < source->constant_count || source->variables[sum->accumulator].type != MD_INT ||
        strncmp(skip_white(parser->next), "+=", 2) != 0) {
        reject(parser, "parallel_range needs one update of the form total += term for an outer int");
        return false;
    }
    parser->next = skip_white(parser->next) + 2;
    size_t first = source->expression_count;
    sum->term = expression(parser, 1);
    if (sum->term == INVALID || !end_statement(parser)) return false;
    for (size_t i = first; i < source->expression_count; ++i) {
        const MdExpr *expr = &source->expressions[i];
        if (expr->kind == MD_VARIABLE && expr->value.variable == sum->accumulator) {
            reject(parser, "parallel_range term cannot read the accumulator");
            return false;
        }
        if (expr->type != MD_INT ||
            (expr->kind != MD_INTEGER && expr->kind != MD_VARIABLE && expr->kind != MD_NEGATE &&
             expr->kind != MD_ADD && expr->kind != MD_SUBTRACT && expr->kind != MD_MULTIPLY)) {
            reject(parser, "parallel_range term supports only integer values, +, - and *");
            return false;
        }
    }
    return true;
}

static bool parallel_range(Routine *routine, const InputLine *line, Parser *parser, Word name) {
    MdParallelSum sum;
    if (!parallel_arguments(parser, &sum) || !block_header(parser)) return false;
    if (routine->cursor == routine->end || routine->lines[routine->cursor].indent <= line->indent ||
        routine->lines[routine->cursor].fence != line->fence) {
        reject(parser, "parallel_range needs an indented accumulator update");
        return false;
    }
    const InputLine *child = &routine->lines[routine->cursor++];
    size_t saved = routine->scope.count;
    sum.variable = declare(parser, name, MD_INT);
    if (sum.variable == INVALID) return false;
    Parser body = line_parser(routine, child);
    bool ok = parallel_term(&body, &sum);
    routine->scope.count = saved;
    if (!ok) return false;
    if (routine->cursor < routine->end && routine->lines[routine->cursor].indent > line->indent) {
        const InputLine *extra = &routine->lines[routine->cursor];
        return error_at(routine->diagnostics, extra->number, extra->indent + 1,
                        "parallel_range allows exactly one accumulator update");
    }
    if (!append_statement(parser, (MdStatement){.kind = MD_PARALLEL_SUM, .line = parser->line,
                                                .value.parallel_sum = sum})) return false;
    /* The scalar IR combines the header and its one update. Keep the second
     * location separately so packs using the original ABI keep their layout. */
    MdSource *source = parser->source;
    if (source->update_capacity < source->statement_count) {
        size_t *lines = realloc(source->update_lines, source->statement_capacity * sizeof(*lines));
        if (!lines) {
            reject(parser, "out of memory");
            return false;
        }
        source->update_lines = lines;
        source->update_capacity = source->statement_capacity;
    }
    source->update_lines[source->statement_count - 1] = child->number;
    return true;
}

static bool range_statement(Routine *routine, const InputLine *line, Parser *parser, unsigned depth) {
    Word name = word_at(parser);
    if (!name.size || reserved(name) || variable(parser, name) != INVALID || !keyword(parser, "in")) {
        reject(parser, "expected for with a new variable and a range");
        return false;
    }
    bool parallel = keyword(parser, "parallel_range");
    if ((!parallel && !keyword(parser, "range")) || !take(parser, '(')) {
        reject(parser, "expected range(...) or parallel_range(...)");
        return false;
    }
    if (parallel) return parallel_range(routine, line, parser, name);
    Arguments arguments;
    if (!argument_list(parser, &arguments, true)) return false;
    if (arguments.count < 1 || arguments.count > 3) {
        reject(parser, "range takes one to three integer arguments");
        return false;
    }
    if (!block_header(parser)) return false;
    MdSource *source = parser->source;
    size_t values[3];
    size_t arg = arguments.first;
    for (size_t i = 0; i < arguments.count; ++i) {
        values[i] = narrow(parser, source->arguments[arg].expression);
        if (values[i] == INVALID) return false;
        if (source->expressions[values[i]].type != MD_INT) {
            reject(parser, "range takes integer arguments");
            return false;
        }
        arg = source->arguments[arg].next;
    }
    if (arguments.count == 3 && source->expressions[values[2]].kind == MD_INTEGER &&
        source->expressions[values[2]].value.integer == 0) {
        reject(parser, "range step cannot be zero");
        return false;
    }
    size_t start = arguments.count > 1 ? values[0] :
        push_expr(parser, (MdExpr){.kind = MD_INTEGER, .type = MD_INT, .value.integer = 0});
    size_t stop = arguments.count > 1 ? values[1] : values[0];
    size_t step = arguments.count == 3 ? values[2] :
        push_expr(parser, (MdExpr){.kind = MD_INTEGER, .type = MD_INT, .value.integer = 1});
    if (start == INVALID || step == INVALID) return false;

    size_t index = source->statement_count;
    size_t saved = routine->scope.count;
    size_t variable_index = declare(parser, name, MD_INT);
    if (variable_index == INVALID) return false;
    if (!append_statement(parser, (MdStatement){.kind = MD_RANGE, .line = parser->line,
                          .value.range = {.variable = variable_index, .start = start, .stop = stop, .step = step}})) {
        return false;
    }
    MdBlock body;
    invalidate_loop_assignments(routine, line);
    bool ok = loop_body(routine, line, parser, depth, INVALID, &body);
    routine->scope.count = saved;
    if (!ok) return false;
    source->statements[index].value.range.body = body;
    source->statements[index].next = source->statement_count;
    return true;
}

static bool parse_statement(Routine *routine, const InputLine *line, unsigned depth, bool *returns) {
    Parser parser = line_parser(routine, line);
    *returns = false;
    if (keyword(&parser, "if")) return if_statement(routine, line, &parser, depth, returns);
    if (keyword(&parser, "while")) return while_statement(routine, line, &parser, depth);
    if (line->english) {
        if (!keyword(&parser, "stop")) return english_line(&parser);
        if (!keyword(&parser, "the") || !keyword(&parser, "loop") || !routine->loops) {
            reject(&parser, "Stop the loop is only allowed inside a loop");
            return false;
        }
        return end_statement(&parser) &&
            append_statement(&parser, (MdStatement){.kind = MD_BREAK, .line = parser.line});
    }
    if (keyword(&parser, "for")) return range_statement(routine, line, &parser, depth);

    MdStatement statement = {.line = line->number};
    if (keyword(&parser, "return")) {
        if (routine->function == INVALID) {
            reject(&parser, "a value can only be returned from a function");
            return false;
        }
        size_t value = code_end(&parser) ? none_literal(&parser) : assignment_value(&parser);
        if (value == INVALID) return false;
        value = convert_type(&parser, value, routine->source->functions[routine->function].type,
                             "return value does not match the function's declared type");
        if (value == INVALID) return false;
        statement.kind = MD_RETURN;
        statement.value.expression = value;
        *returns = true;
    } else if (keyword(&parser, "pass")) {
        statement.kind = MD_PASS;
    } else if (keyword(&parser, "break")) {
        statement.kind = MD_BREAK;
    } else if (keyword(&parser, "continue")) {
        statement.kind = MD_CONTINUE;
    } else {
        return code_line(&parser);
    }
    if ((statement.kind == MD_BREAK || statement.kind == MD_CONTINUE) && !routine->loops) {
        reject(&parser, "break and continue need a loop");
        return false;
    }
    return end_statement(&parser) && append_statement(&parser, statement);
}

static bool parse_block(Routine *routine, size_t indent, unsigned depth, MdBlock *result, bool *returns) {
    result->first = routine->source->statement_count;
    *returns = false;
    while (routine->cursor < routine->end) {
        const InputLine *line = &routine->lines[routine->cursor];
        if (line->indent < indent) break;
        if (line->indent > indent) return error_at(routine->diagnostics, line->number, 1, "unexpected indentation");
        ++routine->cursor;
        bool statement_returns;
        if (!parse_statement(routine, line, depth, &statement_returns)) return false;
        *returns |= statement_returns;
    }
    result->past = routine->source->statement_count;
    return true;
}

static bool dispatch_case(Parser *parser, size_t handle, size_t function, size_t arguments) {
    size_t tag = push_expr(parser, (MdExpr){.kind = MD_INTEGER, .type = MD_INT,
                                          .value.integer = (int64_t)function});
    if (tag == INVALID) return false;
    size_t match = push_expr(parser, (MdExpr){.kind = MD_EQUAL, .type = MD_BOOL,
                                            .value.operands = {handle, tag}});
    size_t value = push_expr(parser, (MdExpr){.kind = MD_CALL, .type = MD_TEXT,
                                            .value.call = {function, arguments}});
    if (match == INVALID || value == INVALID) return false;
    MdSource *source = parser->source;
    size_t branch = source->statement_count;
    if (!append_statement(parser, (MdStatement){.kind = MD_IF, .line = parser->line,
                          .value.branch = {match, {branch + 1, branch + 2}, {0}}}) ||
        !append_statement(parser, (MdStatement){.kind = MD_RETURN, .line = parser->line,
                          .value.expression = value})) return false;
    source->statements[branch].next = source->statement_count;
    return true;
}

static size_t append_dispatch(Parser *parser, MdType type, const bool *referenced, size_t function_count) {
    MdSource *source = parser->source;
    Word name;
    char identifier[64];
    size_t suffix = 0;
    do {
        const char *kind = type == MD_INT ? "int" : "float";
        int size = snprintf(identifier, sizeof(identifier), "algodown_dispatch_%s_%zu", kind, suffix++);
        if (size < 0 || (size_t)size >= sizeof(identifier)) return reject(parser, "too many functions");
        name = (Word){identifier, (size_t)size};
    } while (function_named(source, name, 0) != INVALID);

    size_t parameter = new_variable(parser, (Word){"value", 5}, type);
    size_t selector = new_variable(parser, (Word){"selector", 8}, MD_INT);
    size_t function = source->function_count;
    if (parameter == INVALID || selector == INVALID || !append_function(parser, name, MD_TEXT, parameter, true)) {
        return INVALID;
    }
    size_t argument = variable_ref(parser, parameter), handle = variable_ref(parser, selector);
    Arguments arguments = {INVALID, INVALID, 0};
    if (argument == INVALID || handle == INVALID || !append_argument(parser, &arguments, argument)) return INVALID;

    size_t first = source->statement_count;
    for (size_t i = 0; i < function_count; ++i) {
        if (referenced && referenced[i] && source->variables[source->functions[i].first_parameter].type == type &&
            !dispatch_case(parser, handle, i, arguments.first)) return INVALID;
    }
    const char message[] = "TypeError: invalid callable";
    size_t diagnostic = string_literal(parser, message, sizeof(message) - 1);
    if (diagnostic == INVALID) return INVALID;
    size_t failure = push_expr(parser, (MdExpr){.kind = MD_FAILURE, .type = MD_TEXT,
                                              .value.operands.left = diagnostic});
    if (failure == INVALID || !append_statement(parser, (MdStatement){.kind = MD_RETURN, .line = parser->line,
                                             .value.expression = failure})) return INVALID;
    source->functions[function].body = (MdBlock){first, source->statement_count};
    return function;
}

static bool lower_callables(Parser *parser) {
    MdSource *source = parser->source;
    size_t expressions = source->expression_count, functions = source->function_count;
    bool *referenced = NULL;
    bool invoke_int = false, invoke_float = false;
    for (size_t i = 0; i < expressions; ++i) {
        MdExpr *expr = &source->expressions[i];
        if (callable(expr->type)) {
            if (expr->kind == MD_INTEGER) {
                if (!referenced) referenced = calloc(functions, sizeof(*referenced));
                if (!referenced) {
                    reject(parser, "out of memory");
                    return false;
                }
                referenced[(size_t)expr->value.integer] = true;
            }
            expr->type = MD_INT;
        }
        if (expr->kind == MD_CALL) {
            invoke_int |= expr->value.call.function == CALL_INT;
            invoke_float |= expr->value.call.function == CALL_FLOAT;
        }
    }
    size_t dispatch_int = invoke_int ? append_dispatch(parser, MD_INT, referenced, functions) : INVALID;
    size_t dispatch_float = invoke_float && !parser->failed
        ? append_dispatch(parser, MD_FLOAT, referenced, functions) : INVALID;
    free(referenced);
    if (parser->failed) return false;

    for (size_t i = 0; i < expressions; ++i) {
        MdExpr *expr = &source->expressions[i];
        if (expr->kind != MD_CALL) continue;
        if (expr->value.call.function == CALL_INT) expr->value.call.function = dispatch_int;
        else if (expr->value.call.function == CALL_FLOAT) expr->value.call.function = dispatch_float;
    }
    for (size_t i = 0; i < source->variable_count; ++i) {
        if (callable(source->variables[i].type)) source->variables[i].type = MD_INT;
    }
    for (size_t i = 0; i < functions; ++i) {
        if (callable(source->functions[i].type)) source->functions[i].type = MD_INT;
    }
    return true;
}

static bool check_functions(Routine *routine, const Lines *functions) {
    MdSource *source = routine->source;
    const Diagnostics *diagnostics = routine->diagnostics;
    if (functions->count && functions->items[0].indent) {
        return error_at(diagnostics, functions->items[0].number, 1, "unexpected indentation outside a function");
    }
    routine->lines = functions->items;
    routine->cursor = 0;
    bool ok = true;
    for (size_t i = 0; ok && i < functions->count; ++i) {
        if (!functions->items[i].indent) ok = signature(routine, &functions->items[i]);
    }
    for (size_t i = routine->first_function; ok && i < source->function_count; ++i) {
        const InputLine *header = &functions->items[routine->cursor++];
        MdFunction *function = &source->functions[i];
        routine->function = i;
        routine->end = routine->cursor;
        while (routine->end < functions->count && functions->items[routine->end].indent &&
               functions->items[routine->end].fence == header->fence) ++routine->end;
        if (routine->end == routine->cursor) {
            ok = error_at(diagnostics, header->number, 1, "expected an indented function body");
            break;
        }
        routine->scope.count = source->constant_count;
        routine->scope.present.count = 0;
        Parser parser = line_parser(routine, header);
        for (size_t j = 0; ok && j < function->parameter_count; ++j) {
            ok = activate(&parser, function->first_parameter + j);
        }
        bool returns = false;
        if (ok) ok = parse_block(routine, functions->items[routine->cursor].indent, 0, &function->body, &returns);
        if (ok && routine->cursor != routine->end) {
            ok = error_at(diagnostics, functions->items[routine->cursor].number, 1, "incorrect function indentation");
        }
        if (ok && !returns) {
            if (function->type == NONE_TYPE || optional(function->type)) {
                parser = line_parser(routine, &functions->items[routine->cursor - 1]);
                size_t value = none_literal(&parser);
                ok = value != INVALID && append_statement(&parser, (MdStatement){
                    .kind = MD_RETURN, .line = parser.line, .value.expression = value
                });
                function->body.past = source->statement_count;
            } else {
                ok = error_at(diagnostics, header->number, 1, "function must return a value on every path");
            }
        }
        if (ok && routine->cursor < functions->count && functions->items[routine->cursor].indent) {
            ok = error_at(diagnostics, functions->items[routine->cursor].number, 1, "unexpected indentation outside a function");
        }
    }
    if (ok && routine->cursor != functions->count) {
        ok = error_at(diagnostics, functions->items[routine->cursor].number, 1, "expected a function definition");
    }
    return ok;
}

static bool runtime_lines(Lines *functions, const Diagnostics *diagnostics, size_t line, const char *start) {
    bool ok = true;
    while (ok && *start) {
        const char *end = strchr(start, '\n');
        if (!end) end = start + strlen(start);
        const char *code = skip_white(start);
        if (code < end && *code != '#') {
            char *text = copy_word((Word){start, (size_t)(end - start)});
            if (!text) ok = error_at(diagnostics, line, 1, "out of memory");
            else {
                size_t indent = (size_t)(code - start);
                ok = remember(functions, diagnostics, text, line, indent, indent, line, false, true);
                free(text);
            }
        }
        start = *end ? end + 1 : end;
    }
    return ok;
}

static bool value_runtime(Routine *routine, size_t line, size_t locations[VALUE_FUNCTION_COUNT], bool tuples) {
    const Diagnostics *diagnostics = routine->diagnostics;
    Lines functions = {0};
    bool ok = runtime_lines(&functions, diagnostics, line, md_optional_source);
    if (ok && tuples) ok = runtime_lines(&functions, diagnostics, line, md_tuple_source);
    MdSource *source = routine->source;
    size_t first = source->function_count;
    routine->first_function = first;
    if (ok) ok = check_functions(routine, &functions);
    free_lines(&functions);
    if (!ok) return false;

    static const char *const names[VALUE_FUNCTION_COUNT] = {
        "md_optional_box_float", "md_optional_unwrap_int", "md_optional_unwrap_bool",
        "md_optional_unwrap_text", "md_optional_unwrap_float", "md_optional_display_scalar",
        "md_optional_display_text", "md_optional_display_float", "md_tuple_field", "md_tuple_read",
        "md_tuple_length"
    };
    for (size_t i = 0; i < (tuples ? VALUE_FUNCTION_COUNT : TUPLE_FIELD); ++i) {
        Word name = {names[i], strlen(names[i])};
        locations[i] = function_named(source, name, first);
        if (locations[i] == INVALID) return error_at(diagnostics, line, 1, "incomplete value runtime");
    }
    for (size_t i = first; i < source->function_count; ++i) {
        MdFunction *function = &source->functions[i];
        Word name = {function->name, strlen(function->name)};
        if (function_named(source, name, 0) == i) continue;
        size_t suffix = 0;
        char identifier[64];
        do {
            int size = snprintf(identifier, sizeof(identifier), "algodown_value_%zu_%zu", i, suffix++);
            if (size < 0 || (size_t)size >= sizeof(identifier)) {
                return error_at(diagnostics, line, 1, "too many functions");
            }
            name = (Word){identifier, (size_t)size};
        } while (function_named(source, name, 0) != INVALID);
        char *replacement = copy_word(name);
        if (!replacement) return error_at(diagnostics, line, 1, "out of memory");
        free((void *)function->name);
        function->name = replacement;
    }
    return true;
}

static MdType lower_value_type(MdType type) {
    return type == NONE_TYPE || optional(type) || tuple_type(type) ? MD_TEXT : type;
}

static size_t runtime_slot(const MdExpr *expr) {
    return expr->kind == MD_CALL && expr->value.call.function < CALL_FLOAT
        ? CALL_FLOAT - 1 - expr->value.call.function : INVALID;
}

static bool lower_values(Routine *routine, size_t line) {
    MdSource *source = routine->source;
    size_t count = source->expression_count;
    size_t locations[VALUE_FUNCTION_COUNT];
    bool tuples = false;
    for (size_t i = 0; i < count; ++i) {
        size_t slot = runtime_slot(&source->expressions[i]);
        if (slot >= TUPLE_FIELD && slot < VALUE_FUNCTION_COUNT) {
            tuples = true;
            break;
        }
    }
    bool linked = false;
    for (size_t i = 0; i < count; ++i) {
        MdExpr *expr = &source->expressions[i];
        expr->type = lower_value_type(expr->type);
        size_t slot = runtime_slot(expr);
        if (slot >= VALUE_FUNCTION_COUNT) continue;
        if (!linked && !value_runtime(routine, line, locations, tuples)) return false;
        linked = true;
        source->expressions[i].value.call.function = locations[slot];
    }
    for (size_t i = 0; i < source->variable_count; ++i) {
        source->variables[i].type = lower_value_type(source->variables[i].type);
    }
    for (size_t i = 0; i < source->function_count; ++i) {
        source->functions[i].type = lower_value_type(source->functions[i].type);
    }
    return true;
}

static bool check_lines(MdSource *source, const Diagnostics *diagnostics, const Lines *constants,
                        const Lines *functions, const Lines *main) {
    Routine routine = {.source = source, .diagnostics = diagnostics};
    bool ok = true;
    source->constants.first = source->statement_count;
    for (size_t i = 0; ok && i < constants->count; ++i) {
        ok = constant_declaration(&routine, &constants->items[i]);
    }
    source->constants.past = source->statement_count;
    source->constant_count = routine.scope.count;
    if (ok) ok = check_functions(&routine, functions);
    if (ok) {
        routine.lines = main->items;
        routine.cursor = 0;
        routine.end = main->count;
        routine.function = INVALID;
        routine.scope.count = source->constant_count;
        routine.scope.present.count = 0;
        bool unused;
        size_t indent = main->items[0].english ? main->items[0].indent : 0;
        ok = parse_block(&routine, indent, 0, &source->main, &unused);
        if (ok && routine.cursor != routine.end) {
            ok = error_at(diagnostics, main->items[routine.cursor].number, 1, "incorrect Main indentation");
        }
        Parser parser = line_parser(&routine, &main->items[0]);
        if (ok) ok = lower_callables(&parser);
        if (ok) ok = lower_values(&routine, main->items[0].number);
    }
    free(routine.scope.items);
    free(routine.scope.present.items);
    return ok;
}

static bool project_name(const char *name) {
    if (!((*name >= 'a' && *name <= 'z') || *name == '_')) return false;
    for (; *name; ++name) {
        if (!((*name >= 'a' && *name <= 'z') || *name == '_' || digit(*name))) return false;
    }
    return true;
}

static bool front_matter(char *line, const Diagnostics *diagnostics, size_t number, MdSource *source, bool *versioned, bool *hierarchical,
                         bool (*recognizes_target)(const char *)) {
    char *colon = strchr(line, ':');
    if (!colon) return true;
    *colon++ = '\0';
    trim_right(line, strlen(line));
    char *comment = strstr(colon, " #");
    if (comment) *comment = '\0';
    trim_right(colon, strlen(colon));
    const char *value = skip_white(colon);
    if (md_version_key(line)) {
        if (*versioned) return error_at(diagnostics, number, 1, MD_VERSION_REPEATED);
        *versioned = true;
        *hierarchical = !strcmp(value, MD_SOURCE_HIERARCHICAL);
        if (!md_supported_version(value)) return error_at(diagnostics, number, 1, MD_VERSION_ERROR);
    } else if (strcmp(line, MD_OLD_NAME) == 0) {
        bool ok = error_at(diagnostics, number, 1, MD_OLD_VERSION_KEY);
        if (!diagnostics->capture) fputs("  hint: " MD_OLD_VERSION_HINT "\n", stderr);
        return ok;
    } else if (strcmp(line, "project") == 0) {
        if (!project_name(value)) return error_at(diagnostics, number, 1, "project must use lowercase letters, digits and underscores");
        if (source->project) return error_at(diagnostics, number, 1, "duplicate project name");
        source->project = copy_word((Word){value, strlen(value)});
        if (!source->project) return error_at(diagnostics, number, 1, "out of memory");
    } else if (strcmp(line, "language") == 0) {
        if (!recognizes_target || !recognizes_target(value)) return error_at(diagnostics, number, 1, "unknown language in front matter");
        if (source->target) return error_at(diagnostics, number, 1, "duplicate language setting");
        source->target = copy_word((Word){value, strlen(value)});
        if (!source->target) return error_at(diagnostics, number, 1, "out of memory");
    } else if (strcmp(line, "use") == 0 || strcmp(line, "runs on") == 0 || strcmp(line, "runs_on") == 0) {
        return error_at(diagnostics, number, 1, "this project option is not supported by the native compiler yet");
    }
    return true;
}

static const char *heading(char *text, size_t *level) {
    const char *start = text;
    while (*text == '#') ++text;
    if (text == start || text - start > 6 || !white(*text)) return NULL;
    *level = (size_t)(text - start);
    const char *name = skip_white(text);
    char *end = text + strlen(text);
    while (end > name && end[-1] == '#') --end;
    if (end > name && white(end[-1])) trim_right(text, (size_t)(end - text));
    return name;
}

static bool named_heading(const char *name, const char *section) {
    size_t size = strlen(section);
    return case_prefix(name, section, size) && *skip_white(name + size) == ':';
}

static bool unsupported_heading(const char *name) {
    static const char *const plain[] = {"api", "environment"};
    static const char *const named[] = {
        "abstract class", "class", "record", "interface", "enum", "function",
        "model", "data", "webhook", "algorithm"
    };
    for (size_t i = 0; i < sizeof(plain) / sizeof(*plain); ++i) {
        if (case_equal(name, plain[i])) return true;
    }
    for (size_t i = 0; i < sizeof(named) / sizeof(*named); ++i) {
        if (named_heading(name, named[i])) return true;
    }
    return false;
}

typedef struct {
    char marker;
    size_t length, indent, line;
    bool code;
} Fence;

static size_t fence_length(const char *text) {
    /* ASCII backtick and tilde are the two Markdown fence markers. */
    if (*text != 0x60 && *text != '~') return 0;
    size_t count = 1;
    while (text[count] == *text) ++count;
    return count >= 3 ? count : 0;
}

size_t md_invalid_utf8(const unsigned char *text, size_t length) {
    size_t i = 0;
    while (i < length) {
        unsigned char first = text[i];
        if (first < 0x80) {
            ++i;
            continue;
        }
        size_t width;
        if (first >= 0xc2 && first <= 0xdf) width = 2;
        else if (first >= 0xe0 && first <= 0xef) width = 3;
        else if (first >= 0xf0 && first <= 0xf4) width = 4;
        else return i;
        if (length - i < width) return i;
        unsigned char second = text[i + 1];
        if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
            (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90)) return i;
        for (size_t j = 1; j < width; ++j) {
            if ((text[i + j] & 0xc0) != 0x80) return i + j;
        }
        i += width;
    }
    return INVALID;
}

typedef enum { READ_LINE, READ_END, READ_ERROR, READ_NOMEM } ReadStatus;

static ReadStatus read_line(FILE *input, char **line, size_t *capacity, size_t *length) {
    *length = 0;
    int byte;
    while ((byte = fgetc(input)) != EOF) {
        if (*length == SIZE_MAX - 1) return READ_NOMEM;
        char *data = reserve(*line, *length + 1, capacity, 1);
        if (!data) return READ_NOMEM;
        *line = data;
        data[(*length)++] = (char)byte;
        if (byte == '\n') break;
    }
    if (ferror(input)) return READ_ERROR;
    if (!*length) return READ_END;
    (*line)[*length] = '\0';
    return READ_LINE;
}

/* A line under Main that the full English grammar reads as part of the steps, or refuses, and this reader would pass
 * over: `2) Print 1.`, `2.Print 1.` or a step continued on the next line. `content` is the column of the last step's
 * text, or 0 before the first step. Prose is left alone. */
static bool skipped_step(const char *text, size_t indent, size_t content) {
    if (!*text) return false;
    if (content && indent >= content) return true;
    size_t digits = 0;
    while (digit(text[digits])) ++digits;
    if (!digits || (text[digits] != '.' && text[digits] != ')')) return false;
    char next = text[digits + 1];
    return white(next) || (content && ((next >= 'A' && next <= 'Z') || next == '*'));
}

/* For scalar-only extensions, use the same section boundaries as the full
 * compiler. Never silently drop a test or data declaration on this path. */
static bool scalar_sections(FILE *input, size_t front_lines, const Diagnostics *d, const MdSource *source,
                            Lines *constants, Lines *functions, Lines *main_lines, bool *seen_main) {
    MdArena arena = {0};
    MdBuf text = {0};
    MdErrors errors = {&arena, true, {0}, NULL};
    md_buf_printf(&text, "---\nproject: %s\nalgodown: 0.2\n", source->project);
    for (size_t i = 4; i < front_lines; ++i) md_buf_putc(&text, '\n');
    md_buf_put(&text, "---\n");
    char bytes[8192];
    size_t n;
    while ((n = fread(bytes, 1, sizeof bytes, input)) != 0) md_buf_putn(&text, bytes, n);
    bool ok = !ferror(input) && strlen(text.data) == text.length &&
              md_invalid_utf8((unsigned char *)text.data, text.length) == INVALID;
    if (!ok) error_at(d, front_lines + 1, 1, "expected a UTF-8 scalar body");
    MdSpec *spec = ok ? md_parse_spec(&arena, text.data, &errors) : NULL;
    if (ok && (errors.items.count || spec->tests.count || spec->datasets.count))
        ok = error_at(d, front_lines + 1, 1, "this document requires the full-language checker");
    for (size_t i = 0; ok && i < spec->core.count; ++i) {
        MdCoreSection *s = spec->core.items[i];
        bool entry = md_equal(s->kind, "main"), host = md_equal(s->kind, "host functions");
        if (entry && *seen_main) ok = error_at(d, s->line, 1, "duplicate Main section");
        if (entry) *seen_main = true;
        if (md_equal(s->kind, "constants")) {
            for (size_t j = 0; ok && j < s->items.count; ++j) {
                MdItem item = s->items.items[j];
                ok = remember(constants, d, md_strip_chars(&arena, item.text, "` "), item.line, 0, 0, 0, false, false);
            }
            continue;
        }
        if (!entry && !host && !md_equal(s->kind, "functions") && !md_equal(s->kind, "function")) {
            ok = error_at(d, s->line, 1, "this section requires a full-language backend");
            break;
        }
        for (size_t j = 0; ok && j < s->code.count; ++j) {
            MdCode block = s->code.items[j];
            size_t count = 0;
            const char **lines = md_splitlines(&arena, block.source, &count);
            for (size_t k = 0; ok && k < count; ++k) {
                const char *at = skip_white(lines[k]);
                if (!*at || *at == '#') continue;
                size_t indent = (size_t)(at - lines[k]);
                if (memchr(lines[k], '\t', indent))
                    ok = error_at(d, block.line + k, 1, "indent with spaces in the native compiler");
                else ok = remember(entry ? main_lines : functions, d, lines[k], block.line + k, indent, indent,
                                   block.line - 1, false, host);
            }
        }
    }
    md_vec_free(&errors.items);
    md_buf_free(&text);
    md_arena_free(&arena);
    return ok;
}

static bool check(FILE *input, const Diagnostics *diagnostics, MdSource *source,
                  bool (*recognizes_target)(const char *)) {
    char *line = NULL;
    size_t capacity = 0, number = 0, section_level = 0, content = 0;
    size_t length;
    bool metadata = false, seen_main = false, ok = true, versioned = false, hierarchical = false;
    enum { OUTSIDE, MAIN, FUNCTIONS, HOST_FUNCTIONS, CONSTANTS } section = OUTSIDE;
    enum { NO_BODY, CODE_BODY, ENGLISH_BODY } body = NO_BODY;
    Fence fence = {0};
    Lines constants = {0}, functions = {0}, main = {0};

    while (ok) {
        ReadStatus status = read_line(input, &line, &capacity, &length);
        if (status == READ_END) break;
        ++number;
        if (status != READ_LINE) {
            ok = error_at(diagnostics, number, 1, status == READ_NOMEM ? "out of memory" : "could not read the spec");
            break;
        }
        if (memchr(line, '\0', length)) {
            ok = error_at(diagnostics, number, 1, "unexpected NUL byte in the spec: save the file as UTF-8");
            break;
        }
        size_t invalid = md_invalid_utf8((const unsigned char *)line, length);
        if (invalid != INVALID) {
            ok = error_at(diagnostics, number, invalid + 1, "invalid UTF-8 in the spec");
            break;
        }
        trim_right(line, length);
        char *start = line;
        if (number == 1 && length >= 3 && memcmp(start, "\xef\xbb\xbf", 3) == 0) start += 3;
        char *text = (char *)skip_white(start);
        size_t indent = (size_t)(text - start);
        if (number == 1 && strcmp(start, "---") == 0) {
            metadata = true;
            continue;
        }
        if (metadata) {
            if (strcmp(text, "---") == 0) {
                metadata = false;
                if (hierarchical && source->project) {
                    ok = scalar_sections(input, number, diagnostics, source, &constants, &functions, &main, &seen_main);
                    break;
                }
            } else ok = front_matter(text, diagnostics, number, source, &versioned, &hierarchical, recognizes_target);
            continue;
        }
        size_t marks = indent <= 3 ? fence_length(text) : 0;
        if (fence.length) {
            if (marks >= fence.length && *text == fence.marker && !*skip_white(text + marks)) {
                fence = (Fence){0};
            } else if (fence.code) {
                size_t removed = 0;
                while (removed < fence.indent && start[removed] == ' ') ++removed;
                const char *at = skip_white(start + removed);
                if (*at && *at != '#') {
                    if (memchr(start + removed, '\t', (size_t)(at - start - removed))) {
                        ok = error_at(diagnostics, number, 1, "indent with spaces in the native compiler");
                    } else {
                        Lines *lines = section == MAIN ? &main : &functions;
                        ok = remember(lines, diagnostics, line, number, (size_t)(at - start - removed),
                                      (size_t)(at - line), fence.line, false, section == HOST_FUNCTIONS);
                    }
                }
            }
            continue;
        }
        if (marks) {
            const char *tag = skip_white(text + marks);
            size_t tagged = strcspn(tag, " \t");
            bool code = tagged == strlen("algodown") && strncmp(tag, "algodown", tagged) == 0;
            if (section != OUTSIDE && tagged == strlen(MD_OLD_NAME) && strncmp(tag, MD_OLD_NAME, tagged) == 0) {
                ok = error_at(diagnostics, number, indent + 1, MD_OLD_FENCE);
                if (!diagnostics->capture) fputs("  hint: " MD_OLD_FENCE_HINT "\n", stderr);
                continue;
            }
            if (code && section == MAIN) {
                if (body == ENGLISH_BODY) {
                    ok = error_at(diagnostics, number, indent + 1, "use one form for Main: English steps or algodown fences");
                    continue;
                }
                body = CODE_BODY;
            }
            fence = (Fence){*text, marks, indent, number,
                            code && (section == MAIN || section == FUNCTIONS || section == HOST_FUNCTIONS)};
            continue;
        }
        size_t level = 0;
        const char *name = indent <= 3 ? heading(text, &level) : NULL;
        if (name) {
            if (case_equal(name, "main")) {
                if (seen_main) ok = error_at(diagnostics, number, indent + 1, "duplicate Main section");
                seen_main = true;
                section = MAIN;
                section_level = level;
            } else if (case_equal(name, "functions")) {
                section = FUNCTIONS;
                section_level = level;
            } else if (case_equal(name, "host functions")) {
                section = HOST_FUNCTIONS;
                section_level = level;
            } else if (case_equal(name, "constants")) {
                section = CONSTANTS;
                section_level = level;
            } else if (named_heading(name, "native")) {
                ok = error_at(diagnostics, number, indent + 1, "Native sections are unavailable in the standalone compiler");
                if (!diagnostics->capture) {
                    fputs("  hint: write supported scalar routines in an algodown fence under Functions\n", stderr);
                }
            } else if (unsupported_heading(name)) {
                ok = error_at(diagnostics, number, indent + 1, "this section is not supported by the native compiler yet");
            } else if (level <= section_level) {
                section = OUTSIDE;
            }
            continue;
        }
        if (section == CONSTANTS) {
            if ((*text == '-' || *text == '+' || *text == '*') && white(text[1])) {
                char *entry = (char *)skip_white(text + 1);
                if (*entry == 0x60) {
                    size_t size = strlen(entry);
                    if (size < 2 || entry[size - 1] != 0x60) {
                        ok = error_at(diagnostics, number, indent + 1, "unterminated constant code span");
                        continue;
                    }
                    entry[size - 1] = '\0';
                    ++entry;
                }
                ok = remember(&constants, diagnostics, line, number, 0, (size_t)(entry - line), 0, false, false);
            }
            continue;
        }
        if (section == OUTSIDE) continue;
        const char *after = text;
        while (digit(*after)) ++after;
        if (after == text || *after != '.' || !white(after[1])) {
            if (section == MAIN && body != CODE_BODY && skipped_step(text, indent, content))
                ok = error_at(diagnostics, number, indent + 1, "the scalar reader takes one step per line, numbered `1. `");
            continue;
        }
        if (section == FUNCTIONS || section == HOST_FUNCTIONS) {
            ok = error_at(diagnostics, number, indent + 1, "write native functions in an algodown fence");
            continue;
        }
        if (body == CODE_BODY || (body == NO_BODY && indent > 3)) {
            ok = error_at(diagnostics, number, indent + 1, "use one form for Main: English steps or algodown fences");
            continue;
        }
        if (body == NO_BODY && indent) {
            ok = error_at(diagnostics, number, indent + 1, "start the numbered steps at the left margin");
            continue;
        }
        body = ENGLISH_BODY;
        content = indent + (size_t)(after - text) + 2;
        ok = remember(&main, diagnostics, line, number, indent, (size_t)(after + 1 - line), 0, true, false);
    }

    if (ok && metadata) ok = error_at(diagnostics, 1, 1, "unterminated front matter");
    if (ok && !source->project) ok = error_at(diagnostics, 1, 1, "front matter needs project: a_lowercase_name");
    if (ok && fence.code) ok = error_at(diagnostics, fence.line, 1, "unterminated algodown code fence");
    if (ok && !seen_main) ok = error_at(diagnostics, 1, 1, "expected a Main section");
    if (ok && !main.count) ok = error_at(diagnostics, number, 1, "Main needs a supported statement");
    if (ok) ok = check_lines(source, diagnostics, &constants, &functions, &main);
    free_lines(&constants);
    free_lines(&functions);
    free_lines(&main);
    free(line);
    return ok;
}

bool md_check(FILE *input, const char *path, MdSource *source, bool (*recognizes_target)(const char *)) {
    const Diagnostics diagnostics = {.path = path};
    return check(input, &diagnostics, source, recognizes_target);
}

bool md_check_candidate(FILE *input, MdSource *source, MdCheckError *error) {
    return md_check_candidate_for(input, source, error, NULL);
}

bool md_check_candidate_for(FILE *input, MdSource *source, MdCheckError *error, bool (*recognizes_target)(const char *)) {
    const Diagnostics diagnostics = {.capture = error};
    *error = (MdCheckError){0};
    return check(input, &diagnostics, source, recognizes_target);
}

void md_free_source(MdSource *source) {
    free(source->parameters);
    for (size_t i = 0; i < source->tuple_count; ++i) free(source->tuples[i]);
    free(source->tuples);
    for (size_t i = 0; i < source->variable_count; ++i) free((void *)source->variables[i].name);
    for (size_t i = 0; i < source->expression_count; ++i) {
        if (source->expressions[i].kind == MD_STRING) free((void *)source->expressions[i].value.text);
    }
    free(source->project);
    free(source->target);
    free(source->variables);
    free(source->expressions);
    free(source->statements);
    free(source->update_lines);
    free(source->arguments);
    for (size_t i = 0; i < source->function_count; ++i) free((void *)source->functions[i].name);
    free(source->functions);
}
