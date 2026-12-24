#include "import_python.h"
#include "import_python_format_patterns.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool name_is(const PyNode *node, const char *name) {
    return node && node->kind == PY_Name && md_equal(node->u.Name.id, name);
}

static bool literal_text(const PyNode *node) {
    return node && node->kind == PY_Constant && node->u.Constant.kind == PY_C_STR &&
           !memchr(node->u.Constant.text, 0, node->u.Constant.size);
}

static bool matches(MdArena *arena, PyList body, const char *pattern) {
    PySyntaxError error = {0};
    const PyNode *reference = py_parse(arena, pattern, &error);
    if (!reference || reference->u.Module.body.count != body.count) return false;
    for (size_t i = 0; i < body.count; ++i) {
        if (!md_equal(py_unparse(arena, body.items[i]), py_unparse(arena, reference->u.Module.body.items[i]))) return false;
    }
    return true;
}

static bool matching_function(const ModuleSource *source, const char *name, const char *pattern) {
    const PyNode *node = md_map_get(&source->bindings, name);
    if (!node || node->kind != PY_FunctionDef || node->u.FunctionDef.decorator_list.count) return false;
    PyList body = node->u.FunctionDef.body;
    if (body.count && body.items[0]->kind == PY_Expr && literal_text(body.items[0]->u.Expr.value)) {
        ++body.items;
        --body.count;
    }
    return matches(source->arena, body, pattern);
}

static void quote(MdBuf *out, const char *text) {
    md_python_put_text(out, &(PyNode){.kind = PY_Constant,
        .u.Constant = {.kind = PY_C_STR, .text = text, .size = strlen(text)}});
}

static void emit_special(MdBuf *code, const char *name, const PyNode **messages) {
    static const char *const forms[] = {"nan", "-inf", "+inf"};
    md_buf_printf(code, "def %s_special(form: str) -> str:\n", name);
    for (size_t i = 0; i < sizeof forms / sizeof *forms; ++i) {
        md_buf_printf(code, "    if form == \"%s\":\n        return ", forms[i]);
        md_python_put_text(code, messages[i]);
        md_buf_putc(code, '\n');
    }
    md_buf_put(code, "    return \"\"\n\n");
}

static void emit_grouping(MdBuf *code, const char *name, const char *separators) {
    const char *const check_precision =
        "    if explicit and digits < 0:\n        return fail(\"ValueError: Format specifier missing precision\")\n";
    md_buf_put(code, separators);
    md_buf_printf(code,
        "def %s_int_digits(value: int, digits: int, explicit: bool, locale: str) -> str:\n%s"
        "    return md_import_py_comma_integer(str(value), digits, %s_thousands_separator(locale), %s_decimal_separator(locale))\n\n",
        name, check_precision, name, name);
    md_buf_printf(code,
        "def %s_float_digits(value: float, digits: int, explicit: bool, locale: str) -> str:\n"
        "    form = md_import_py_nonfinite(value)\n"
        "    if form != \"\":\n"
        "        return %s_special(form)\n%s"
        "    return md_import_py_comma_float(value, digits, %s_thousands_separator(locale), %s_decimal_separator(locale))\n\n",
        name, name, check_precision, name, name);
    md_buf_printf(code,
        "def %s_text_digits(value: str, digits: int, explicit: bool, locale: str) -> str:\n"
        "    thousands = %s_thousands_separator(locale)\n"
        "    decimal = %s_decimal_separator(locale)\n"
        "    clean = md_import_py_local_number(value, thousands, decimal)\n"
        "    form = md_import_py_numeric_form(clean, 1)\n"
        "    if form == \"\":\n"
        "        return clean\n"
        "    special = %s_special(form)\n"
        "    if special != \"\":\n"
        "        return special\n%s"
        "    power = md_import_py_format_marker(form, 101)\n"
        "    if power < len(form):\n"
        "        return md_import_py_comma_float(md_import_py_format_float(form, power), digits, thousands, decimal)\n"
        "    return md_import_py_comma_integer(form, digits, thousands, decimal)\n\n",
        name, name, name, name, check_precision);
    const char *const types[] = {"int", "float", "str"};
    const char *const suffixes[] = {"int", "float", "text"};
    for (size_t i = 0; i < sizeof types / sizeof *types; ++i) {
        const char *type = types[i], *suffix = suffixes[i];
        md_buf_printf(code,
            "def %s_%s(value: %s, digits: int, locale: str) -> str:\n"
            "    return %s_%s_digits(value, digits, False, locale)\n\n"
            "def %s_optional_%s(value: %s, ndigits: int | None = None, locale: str = \"\", *, digits: int | None = None) -> str:\n"
            "    if digits is not None:\n"
            "        if ndigits is not None:\n            return fail(\"TypeError: precision supplied twice\")\n"
            "        ndigits = digits\n"
            "    if ndigits is None:\n        return %s_%s(value, -1, locale)\n"
            "    return %s_%s_digits(value, ndigits, True, locale)\n\n",
            name, suffix, type, name, suffix, name, suffix, type, name, suffix, name, suffix);
    }
}

typedef struct {
    int exponent;
    const char *message;
} Scale;

static bool read_scales(const ModuleSource *source, Scale *scales, size_t *count) {
    const char *marker = md_python_from_symbol(source, "NS_");
    const char *translate = md_python_from_symbol(source, "_ngettext");
    if (!marker || !translate || !md_equal(marker, ".i18n._ngettext_noop") ||
        !md_equal(translate, ".i18n._ngettext")) return false;
    const PyNode *powers = md_python_readonly_table(source, "powers");
    const PyNode *labels = md_python_readonly_table(source, "human_powers");
    if (!powers || powers->kind != PY_ListComp || !labels || labels->kind != PY_Tuple) return false;
    const PyNode *power = powers->u.ListComp.elt;
    const PyNode *generator = powers->u.ListComp.generators.count == 1 ? powers->u.ListComp.generators.items[0] : NULL;
    if (!generator || generator->u.comprehension.ifs.count || generator->u.comprehension.is_async ||
        generator->u.comprehension.target->kind != PY_Name || power->kind != PY_BinOp || power->u.BinOp.op != PY_Pow ||
        !name_is(power->u.BinOp.right, generator->u.comprehension.target->u.Name.id)) return false;
    const PyNode *base = power->u.BinOp.left;
    const PyNode *exponents = generator->u.comprehension.iter;
    if (base->kind != PY_Constant || base->u.Constant.kind != PY_C_INT || base->u.Constant.big ||
        base->u.Constant.integer != 10 || exponents->kind != PY_Tuple) return false;
    PyList values = exponents->u.List.elts, messages = labels->u.List.elts;
    if (values.count < 2 || values.count > *count || values.count != messages.count) return false;
    int previous = 0;
    for (size_t i = 0; i < values.count; ++i) {
        const PyNode *exponent = values.items[i], *label = messages.items[i];
        if (exponent->kind != PY_Constant || exponent->u.Constant.kind != PY_C_INT || exponent->u.Constant.big ||
            exponent->u.Constant.integer <= previous || exponent->u.Constant.integer > 100 ||
            label->kind != PY_Call || !name_is(label->u.Call.func, "NS_") ||
            label->u.Call.keywords.count || label->u.Call.args.count != 2) return false;
        const PyNode *singular = label->u.Call.args.items[0], *plural = label->u.Call.args.items[1];
        if (!literal_text(singular) || !literal_text(plural) ||
            !md_equal(singular->u.Constant.text, plural->u.Constant.text) ||
            strchr(singular->u.Constant.text, '%')) return false;
        previous = (int)exponent->u.Constant.integer;
        scales[i] = (Scale){previous, singular->u.Constant.text};
    }
    *count = values.count;
    return true;
}

typedef struct {
    const char *formula;
    const char *branches;
    size_t count;
} PluralRule;

/* Recognize the plural expressions shipped by humanize. The checked
 * comparisons operate on the exact integer returned by Python's ceil. */
static const PluralRule plural_rules[] = {
    {"0", "", 1},
    {"n!=1", "    if count == \"1\":\n        return 0\n", 2},
    {"n>1", "    if count == \"0\" or count == \"1\":\n        return 0\n", 2},
    {"n%10==1&&n%100!=11?0:n%10>=2&&n%10<=4&&(n%100<10||n%100>=20)?1:2",
     "    tens = md_import_py_decimal_mod(count, 100)\n"
     "    tail = tens % 10\n"
     "    if tail == 1 and tens != 11:\n        return 0\n"
     "    if 2 <= tail and tail <= 4 and (tens < 10 or tens >= 20):\n        return 1\n", 3},
    {"n==1?0:n%10>=2&&n%10<=4&&(n%100<10||n%100>=20)?1:2",
     "    tens = md_import_py_decimal_mod(count, 100)\n"
     "    tail = tens % 10\n"
     "    if count == \"1\":\n        return 0\n"
     "    if 2 <= tail and tail <= 4 and (tens < 10 or tens >= 20):\n        return 1\n", 3},
    {"(n==1)?0:(n>=2&&n<=4)?1:2",
     "    if count == \"1\":\n        return 0\n"
     "    if count == \"2\" or count == \"3\" or count == \"4\":\n        return 1\n", 3},
    {"n%100==1?0:n%100==2?1:n%100==3||n%100==4?2:3",
     "    tens = md_import_py_decimal_mod(count, 100)\n"
     "    if tens == 1:\n        return 0\n"
     "    if tens == 2:\n        return 1\n"
     "    if tens == 3 or tens == 4:\n        return 2\n", 4},
};

static const PluralRule *plural_rule(MdArena *arena, const MdImportCatalog *catalog) {
    const char *expression = md_catalog_plural_rule(arena, catalog);
    size_t length = strlen(expression);
    for (size_t i = 0; i < sizeof plural_rules / sizeof *plural_rules; ++i) {
        const char *formula = plural_rules[i].formula;
        size_t width = strlen(formula);
        if (md_equal(expression, formula) ||
            (length == width + 2 && expression[0] == '(' && expression[length - 1] == ')' &&
                memcmp(expression + 1, formula, width) == 0)) return &plural_rules[i];
    }
    return NULL;
}

static void emit_word_label(MdBuf *code, MdArena *arena, const char *label) {
    const char *percent = strchr(label, '%');
    if (!percent) {
        quote(code, label);
        return;
    }
    MdBuf literal = {0};
    for (const char *p = label; *p; ++p) {
        if (*p != '%') {
            md_buf_putc(&literal, *p);
            continue;
        }
        if (p[1] == '%') {
            md_buf_putc(&literal, '%');
            ++p;
            continue;
        }
        const char *message = p[1] == '(' ? "TypeError: format requires a mapping" :
                              !p[1] ? "ValueError: incomplete format" : "TypeError: not enough arguments for format string";
        md_buf_put(code, "fail(");
        quote(code, message);
        md_buf_putc(code, ')');
        md_buf_free(&literal);
        return;
    }
    quote(code, md_buf_take(&literal, arena));
    md_buf_free(&literal);
}

static bool emit_words(MdBuf *code, const ModuleSource *source, const char *name, const Scale *scales, size_t count,
                       const char **reason) {
    const MdImportCatalogs *catalogs = source->catalogs;
    for (size_t i = 0; i < catalogs->count; ++i) {
        const PluralRule *rule = plural_rule(source->arena, &catalogs->items[i]);
        if (!rule) {
            *reason = md_format(source->arena, "catalog %s uses an unsupported plural rule", catalogs->items[i].locale);
            return false;
        }
        md_buf_printf(code, "def %s_plural_%zu(count: str) -> int:\n%s    return %zu\n\n",
                      name, i, rule->branches, rule->count - 1);
    }
    md_buf_printf(code, "def %s_word(unit: int, count: str, locale: str) -> str:\n", name);
    for (size_t i = 0; i < catalogs->count; ++i) {
        const MdImportCatalog *catalog = &catalogs->items[i];
        size_t forms = plural_rule(source->arena, catalog)->count;
        md_buf_put(code, "    if ");
        md_python_catalog_test(code, catalog, "locale");
        md_buf_printf(code, ":\n        form = %s_plural_%zu(count)\n", name, i);
        for (size_t j = 0; j < count; ++j) {
            md_buf_printf(code, "        if unit == %zu:\n", j);
            for (size_t k = 0; k < forms; ++k) {
                const char *label = md_catalog_plural_message(source->arena, catalog, scales[j].message,
                                                              scales[j].message, k, scales[j].message);
                if (k + 1 < forms) md_buf_printf(code, "            if form == %zu:\n                return ", k);
                else md_buf_put(code, "            return ");
                emit_word_label(code, source->arena, label);
                md_buf_putc(code, '\n');
            }
        }
    }
    for (size_t j = 0; j < count; ++j) {
        md_buf_printf(code, "    if unit == %zu:\n        return ", j);
        quote(code, scales[j].message);
        md_buf_putc(code, '\n');
    }
    md_buf_put(code, "    return \"\"\n\n");
    return true;
}

static void emit_units(MdBuf *code, const char *name, const Scale *scales, size_t count) {
    md_buf_printf(code,
        "def %s_int(value: int, digits: int, locale: str) -> str:\n"
        "    return %s_format(str(value), digits, None, locale)\n\n"
        "def %s_float(value: float, digits: int, locale: str) -> str:\n"
        "    return %s_format(md_import_py_numeric_float(value), digits, None, locale)\n\n"
        "def %s_text(value: str, digits: int, locale: str) -> str:\n"
        "    form = md_import_py_numeric_text(value)\n"
        "    if form == \"\":\n        return value\n"
        "    return %s_format(form, digits, None, locale)\n\n"
        "def %s_format(form: str, digits: int, pattern: str | None, locale: str) -> str:\n"
        "    special = %s_special(form)\n"
        "    if special != \"\":\n        return special\n"
        "    start = 0\n"
        "    prefix = \"\"\n"
        "    if utf8_byte(form, 0) == 45:\n"
        "        start = 1\n"
        "        prefix = \"-\"\n"
        "    if len(form) - start <= %d or len(form) - start > %d:\n"
        "        return form\n"
        "    places = max(0, digits)\n"
        "    magnitude = md_import_py_digits(form, start, len(form))\n"
        "    binary = md_import_py_decimal_float(magnitude, 0)\n",
        name, name, name, name, name, name, name, name, scales[0].exponent, scales[count - 1].exponent);
    for (size_t i = 1; i < count; ++i) {
        int upper = scales[i].exponent, lower = scales[i - 1].exponent;
        bool last = i + 1 == count;
        const char *indent = last ? "    " : "        ";
        if (!last) md_buf_printf(code, "    if len(magnitude) <= %d:\n", upper);
        md_buf_printf(code, "%schopped = binary / 1e%d\n"
                            "%swritten = md_import_py_fixed_or_percent(chopped, places, pattern)\n"
                            "%spromote = False\n"
                            "%sif pattern is not None:\n"
                            "%s    promote = md_import_py_format_equals(written, 1e%d)\n"
                            "%selse:\n", indent, lower, indent, indent, indent, indent, upper - lower, indent);
        if (upper - lower < 16) {
            md_buf_printf(code, "%s    promote = written == md_import_py_fixed(1e%d, places)\n", indent, upper - lower);
        } else {
            md_buf_printf(code, "%s    promote = chopped == 1e%d\n", indent, upper - lower);
        }
        md_buf_printf(code, "%sif promote:\n"
                            "%s    chopped = binary / 1e%d\n"
                            "%s    return prefix + md_import_py_fixed_or_percent(chopped, places, pattern) + \" \" + %s_word(%zu, md_import_py_ceil_text(chopped), locale)\n"
                            "%sreturn prefix + written + \" \" + %s_word(%zu, md_import_py_ceil_text(chopped), locale)\n",
                      indent, indent, upper, indent, name, i, indent, name, i - 1);
    }
    md_buf_putc(code, '\n');
    md_buf_printf(code,
        "def %s_format_int(value: int, format: str = \"%%.1f\", locale: str = \"\", *, pattern: str | None = None) -> str:\n"
        "    if pattern is not None:\n        format = pattern\n"
        "    return %s_format(str(value), 1, format, locale)\n\n"
        "def %s_format_float(value: float, format: str = \"%%.1f\", locale: str = \"\", *, pattern: str | None = None) -> str:\n"
        "    if pattern is not None:\n        format = pattern\n"
        "    return %s_format(md_import_py_numeric_float(value), 1, format, locale)\n\n"
        "def %s_format_text(value: str, format: str = \"%%.1f\", locale: str = \"\", *, pattern: str | None = None) -> str:\n"
        "    if pattern is not None:\n        format = pattern\n"
        "    form = md_import_py_numeric_text(value)\n"
        "    if form == \"\":\n        return value\n"
        "    return %s_format(form, 1, format, locale)\n\n", name, name, name, name, name, name);
}

static void emit_scientific(MdBuf *code, const char *name, const PyNode *exponents) {
    md_buf_printf(code, "def %s_exponent(code: int) -> str:\n", name);
    for (size_t i = 0; i < exponents->u.Dict.keys.count; ++i) {
        const PyNode *key = exponents->u.Dict.keys.items[i];
        md_buf_printf(code, "    if code == %u:\n        return ", (unsigned char)key->u.Constant.text[0]);
        md_python_put_text(code, exponents->u.Dict.values.items[i]);
        md_buf_putc(code, '\n');
    }
    md_buf_printf(code, "    return \"\"\n\n"
        "def %s_finite(value: float, precision: int) -> str:\n"
        "    if precision < 0:\n        return fail(\"ValueError: Format specifier missing precision\")\n"
        "    notation = md_import_py_scientific_repr(value, precision)\n"
        "    marker = md_import_py_format_marker(notation, 101)\n"
        "    result = \"\"\n"
        "    for offset in range(marker):\n"
        "        result += md_import_py_ascii_char(utf8_byte(notation, offset))\n"
        "    result += \" x 10\"\n"
        "    for offset in range(marker + 1, len(notation)):\n"
        "        result += %s_exponent(utf8_byte(notation, offset))\n"
        "    return result\n\n", name, name);
}

static void emit_notation(MdBuf *code, const char *name, const char *finite, bool precision) {
    const char *parameter = precision ? ", precision: int = 2" : "";
    const char *argument = precision ? ", precision" : "";
    md_buf_printf(code, "def %s_int(value: int%s) -> str:\n"
        "    return %s_float(value%s)\n\n", name, parameter, name, argument);
    md_buf_printf(code, "def %s_float(value: float%s) -> str:\n"
        "    special = md_import_py_nonfinite(value)\n"
        "    if special != \"\":\n"
        "        return %s_special(special)\n"
        "    return %s(value%s)\n\n", name, parameter, name, finite, argument);
    md_buf_printf(code, "def %s_text(value: str%s) -> str:\n"
        "    form = md_import_py_numeric_form(value, 2)\n"
        "    if form == \"\":\n"
        "        return value\n"
        "    power = md_import_py_format_marker(form, 101)\n"
        "    if power == len(form):\n"
        "        return %s_special(form)\n"
        "    return %s(md_import_py_format_float(form, power)%s)\n\n", name, parameter, name, finite, argument);
}

static void emit_optional_clamp(MdBuf *code, const char *name, const char *type) {
    md_buf_printf(code,
        "def %s_bound_%s(bound: %s | None) -> %s:\n"
        "    if bound is None:\n        return 0\n"
        "    return bound\n\n", name, type, type, type);
    md_buf_printf(code,
        "def %s_optional_token_%s(value: %s, floor: %s | None, ceiling: %s | None, before: str | None, after: str | None) -> str | None:\n",
        name, type, type, type, type);
    if (md_equal(type, "float")) md_buf_put(code,
        "    if md_import_py_nonfinite(value) != \"\":\n        return \"\"\n");
    md_buf_put(code,
        "    if floor is not None and value < floor:\n        return before\n"
        "    if ceiling is not None and value > ceiling:\n        return after\n"
        "    return \"\"\n\n");
    const char *const forms[] = {"", "format_", "callback_"};
    for (size_t i = 0; i < sizeof forms / sizeof *forms; ++i) {
        const char *form = forms[i];
        md_buf_printf(code, "def %s_optional_%s%s(value: %s | None, ", name, form, type, type);
        if (i == 1) md_buf_put(code, "pattern: str = \"{:}\", ");
        if (i == 2) md_buf_printf(code, "formatter: Callable[[%s], str], ", type);
        md_buf_printf(code,
            "floor: %s | None = None, ceiling: %s | None = None, before: str | None = \"<\", after: str | None = \">\") -> str | None:\n"
            "    if value is None:\n        return None\n"
            "    formatted = %s_%s%s(value, ", type, type, name, form, type);
        if (i == 1) md_buf_put(code, "pattern, ");
        if (i == 2) md_buf_put(code, "formatter, ");
        md_buf_printf(code,
            "floor is not None, %s_bound_%s(floor), ceiling is not None, %s_bound_%s(ceiling), \"\", \"\")\n"
            "    token = %s_optional_token_%s(value, floor, ceiling, before, after)\n"
            "    if token is None:\n        return fail(\"TypeError: unsupported operand type(s) for +: 'NoneType' and 'str'\")\n"
            "    return token + formatted\n\n", name, type, name, type, name, type);
    }
}

static void emit_clamp(MdBuf *code, const char *name) {
    const char *const types[] = {"int", "float"};
    for (size_t i = 0; i < sizeof types / sizeof *types; ++i) {
        const char *type = types[i];
        md_buf_printf(code,
            "def %s_value_%s(value: %s, has_floor: bool, floor: %s, has_ceil: bool, ceiling: %s) -> %s:\n"
            "    if has_floor and value < floor:\n        return floor\n"
            "    if has_ceil and value > ceiling:\n        return ceiling\n"
            "    return value\n\n"
            "def %s_token_%s(value: %s, has_floor: bool, floor: %s, has_ceil: bool, ceiling: %s, before: str, after: str) -> str:\n"
            "    if has_floor and value < floor:\n        return before\n"
            "    if has_ceil and value > ceiling:\n        return after\n"
            "    return \"\"\n\n"
            "def %s_%s(value: %s, has_floor: bool, floor: %s, has_ceil: bool, ceiling: %s, before: str, after: str) -> str:\n",
            name, type, type, type, type, type, name, type, type, type, type, name, type, type, type, type);
        if (i) md_buf_printf(code,
            "    special = md_import_py_nonfinite(value)\n"
            "    if special != \"\":\n        return %s_special(special)\n", name);
        md_buf_printf(code,
            "    token = %s_token_%s(value, has_floor, floor, has_ceil, ceiling, before, after)\n"
            "    return token + str(%s_value_%s(value, has_floor, floor, has_ceil, ceiling))\n\n", name, type, name, type);
        md_buf_printf(code,
            "def %s_format_%s(value: %s, pattern: str, has_floor: bool, floor: %s, has_ceil: bool, ceiling: %s, before: str, after: str) -> str:\n",
            name, type, type, type, type);
        if (i) md_buf_printf(code,
            "    special = md_import_py_nonfinite(value)\n"
            "    if special != \"\":\n        return %s_special(special)\n", name);
        md_buf_printf(code,
            "    token = %s_token_%s(value, has_floor, floor, has_ceil, ceiling, before, after)\n"
            "    selected = %s_value_%s(value, has_floor, floor, has_ceil, ceiling)\n"
            "    return token + md_import_py_brace_format(selected, str(selected), pattern)\n\n",
            name, type, name, type);
        md_buf_printf(code,
            "def %s_callback_%s(value: %s, formatter: Callable[[%s], str], has_floor: bool, floor: %s, has_ceil: bool, ceiling: %s, before: str, after: str) -> str:\n",
            name, type, type, type, type, type);
        if (i) md_buf_printf(code,
            "    special = md_import_py_nonfinite(value)\n"
            "    if special != \"\":\n        return %s_special(special)\n", name);
        md_buf_printf(code,
            "    token = %s_token_%s(value, has_floor, floor, has_ceil, ceiling, before, after)\n"
            "    return token + formatter(%s_value_%s(value, has_floor, floor, has_ceil, ceiling))\n\n",
            name, type, name, type);
        emit_optional_clamp(code, name, type);
    }
    md_buf_printf(code,
        "def %s_fixed(value: float, has_floor: bool, floor: float, has_ceil: bool, ceiling: float, before: str, after: str, places: int, percent: bool) -> str:\n"
        "    special = md_import_py_nonfinite(value)\n"
        "    if special != \"\":\n        return %s_special(special)\n"
        "    token = %s_token_float(value, has_floor, floor, has_ceil, ceiling, before, after)\n"
        "    limited = %s_value_float(value, has_floor, floor, has_ceil, ceiling)\n"
        "    suffix = \"\"\n"
        "    if percent:\n        limited *= 100.0\n        suffix = \"%%\"\n"
        "    if md_import_py_nonfinite(limited) != \"\":\n        return token + str(limited) + suffix\n"
        "    return token + md_import_py_fixed(limited, max(0, places)) + suffix\n\n",
        name, name, name, name);
}

static void emit_metric(MdBuf *code, const char *name, MdArena *arena) {
    /* Python delegates log10 on binary64 values to the host math library.
       Derive the exact crossings at import time so generated targets agree. */
    md_buf_printf(code, "def %s_exponent(value: float) -> int:\n", name);
    for (int exponent = 33; exponent >= -30; --exponent) {
        double boundary = strtod(md_format(arena, "1e%d", exponent), NULL);
        while (log10(boundary) < exponent) boundary = nextafter(boundary, INFINITY);
        double previous = nextafter(boundary, 0.0);
        while (log10(previous) >= exponent) {
            boundary = previous;
            previous = nextafter(boundary, 0.0);
        }
        md_buf_printf(code, "    if value >= %.17e:\n        return %d\n", boundary, exponent);
    }
    md_buf_put(code, "    return -31\n\n");
    md_buf_printf(code, "def %s_scale(group: int) -> float:\n", name);
    for (int group = -10; group <= 10; ++group) {
        if (group) md_buf_printf(code, "    if group == %d:\n        return 1e%d\n", group, group * 3);
    }
    md_buf_put(code, "    return 1.0\n\n");
    static const char *const prefixes[] = {"q", "r", "y", "z", "a", "f", "p", "n", "μ", "m",
                                           "", "k", "M", "G", "T", "P", "E", "Z", "Y", "R", "Q"};
    md_buf_printf(code, "def %s_prefix(group: int) -> str:\n", name);
    for (int group = -10; group <= 10; ++group) {
        if (group) md_buf_printf(code, "    if group == %d:\n        return \"%s\"\n", group, prefixes[group + 10]);
    }
    md_buf_printf(code, "    return \"\"\n\n"
        "def %s_float(value: float, unit: str = \"\", precision: int = 3) -> str:\n"
        "    special = md_import_py_nonfinite(value)\n"
        "    if special != \"\":\n        return %s_special(special)\n"
        "    exponent = 0\n"
        "    if value != 0.0:\n        exponent = %s_exponent(abs(value))\n"
        "    if exponent >= 33 or exponent < -30:\n        return scientific_float(value, precision - 1) + unit\n"
        "    group = exponent // 3\n"
        "    prefix = %s_prefix(group)\n"
        "    number = md_import_py_fixed(value / %s_scale(group), max(0, precision - exponent %% 3 - 1))\n"
        "    if (prefix == \"\" and unit == \"\") or unit == \"°\" or unit == \"′\" or unit == \"″\":\n"
        "        return number + prefix + unit\n"
        "    return number + \" \" + prefix + unit\n\n"
        "def %s_int(value: int, unit: str = \"\", precision: int = 3) -> str:\n"
        "    return %s_float(value, unit, precision)\n\n", name, name, name, name, name, name, name);
}

static void emit_integer_size(MdBuf *code, const char *name, size_t count) {
    md_buf_printf(code,
        "def %s_bigint_output(value: str, binary: bool, gnu: bool, places: int, pattern: str | None) -> str:\n"
        "    start = 0\n"
        "    sign = utf8_byte(value, 0)\n"
        "    if sign == 45 or sign == 43:\n        start = 1\n"
        "    if start == len(value):\n        return fail(\"ValueError: expected a decimal integer\")\n"
        "    for offset in range(start, len(value)):\n"
        "        digit = utf8_byte(value, offset)\n"
        "        if digit < 48 or digit > 57:\n            return fail(\"ValueError: expected a decimal integer\")\n"
        "    while start + 1 < len(value) and utf8_byte(value, start) == 48:\n        start += 1\n"
        "    if len(value) - start > %zu:\n"
        "        return fail(\"OverflowError: integer division result too large for a float\")\n"
        "    digits = md_import_py_digits(value, start, len(value))\n"
        "    if len(digits) < 4:\n"
        "        small = md_import_py_accumulate(digits, 0, len(digits))\n"
        "        if sign == 45:\n            small = -small\n"
        "        return %s_int_output(small, binary, gnu, places, pattern)\n"
        "    bits = binary or gnu\n"
        "    base = 1000\n"
        "    if bits:\n        base = 1024\n"
        "    unit = str(base)\n"
        "    for index in range(%zu):\n"
        "        unit = md_import_py_decimal_times(unit, base)\n"
        "        if index == %zu or md_import_py_decimal_less(digits, unit):\n"
        "            power = -3 * (index + 2)\n"
        "            coefficient = digits\n"
        "            if bits:\n"
        "                power = -10 * (index + 2)\n"
        "                coefficient = md_import_py_scale_decimal(digits, 5, -power)\n"
        "            if md_import_py_overflows(coefficient, len(coefficient) + power):\n"
        "                return fail(\"OverflowError: integer division result too large for a float\")\n"
        "            scaled = base * md_import_py_decimal_float(coefficient, power)\n"
        "            if sign == 45:\n                scaled = -scaled\n"
        "            rendered = str(scaled)\n"
        "            if pattern is not None:\n"
        "                rendered = md_import_py_percent_format(scaled, rendered, pattern)\n"
        "            elif md_import_py_nonfinite(scaled) == \"\":\n"
        "                rendered = md_import_py_fixed(scaled, max(0, places))\n"
        "            return rendered + %s_suffix(index, binary, gnu)\n"
        "    return \"\"\n\n", name, 309 + 4 * (count + 1), name, count, count - 1, name);
}

static bool emit_size(MdBuf *code, const ModuleSource *source, const char *name) {
    const PyNode *table = md_python_readonly_table(source, "suffixes");
    if (!table || table->kind != PY_Dict || table->u.Dict.keys.count != 3) return false;
    const PyNode *decimal = NULL, *binary = NULL, *gnu = NULL;
    for (size_t i = 0; i < table->u.Dict.keys.count; ++i) {
        const PyNode *key = table->u.Dict.keys.items[i];
        const PyNode *value = table->u.Dict.values.items[i];
        if (!literal_text(key)) return false;
        if (md_equal(key->u.Constant.text, "decimal")) decimal = value;
        if (md_equal(key->u.Constant.text, "binary")) binary = value;
        if (md_equal(key->u.Constant.text, "gnu")) gnu = value;
    }
    if (!decimal || !binary || decimal->kind != PY_Tuple || binary->kind != PY_Tuple || !literal_text(gnu)) return false;
    size_t count = gnu->u.Constant.size;
    if (count < 1 || count > 10 || decimal->u.List.elts.count != count || binary->u.List.elts.count != count) return false;
    md_buf_printf(code, "def %s_suffix(index: int, binary: bool, gnu: bool) -> str:\n", name);
    for (size_t i = 0; i < count; ++i) {
        if (!literal_text(decimal->u.List.elts.items[i]) || !literal_text(binary->u.List.elts.items[i]) ||
            (unsigned char)gnu->u.Constant.text[i] >= 128) return false;
        char letter[2] = {gnu->u.Constant.text[i], 0};
        md_buf_printf(code, "    if index == %zu:\n        if gnu:\n            return ", i);
        quote(code, letter);
        md_buf_put(code, "\n        if binary:\n            return ");
        md_python_put_text(code, binary->u.List.elts.items[i]);
        md_buf_put(code, "\n        return ");
        md_python_put_text(code, decimal->u.List.elts.items[i]);
        md_buf_putc(code, '\n');
    }
    md_buf_printf(code, "    return \"\"\n\n"
        "def %s_unit(index: int, bits: bool) -> float:\n", name);
    for (size_t i = 0; i < count; ++i) {
        md_buf_printf(code, "    if index == %zu:\n        if bits:\n            return %.17e\n        return 1e%zu\n",
                      i, ldexp(1.0, (int)(10 * (i + 2))), 3 * (i + 2));
    }
    md_buf_printf(code, "    return 1.0\n\n"
        "def %s_boundary(index: int, bits: bool) -> float:\n"
        "    if bits:\n        return %s_unit(index, True)\n", name, name);
    for (size_t i = 0; i + 1 < count; ++i) {
        size_t exponent = 3 * (i + 2);
        double boundary = strtod(md_format(source->arena, "1e%zu", exponent), NULL);
        char digits[48];
        /* Python compares a float to the exact integer boundary. */
        if (snprintf(digits, sizeof digits, "%.0f", boundary) <= (int)exponent)
            boundary = nextafter(boundary, INFINITY);
        md_buf_printf(code, "    if index == %zu:\n        return %.17e\n", i, boundary);
    }
    md_buf_printf(code, "    return %s_unit(index, False)\n\n"
        "def %s_float_output(value: float, binary: bool, gnu: bool, places: int, pattern: str | None) -> str:\n"
        "    bits = binary or gnu\n"
        "    base = 1000\n"
        "    if bits:\n        base = 1024\n"
        "    magnitude = abs(value)\n"
        "    if magnitude == 1.0 and not gnu:\n        return md_import_py_numeric_float(value) + \" Byte\"\n"
        "    if magnitude < base:\n"
        "        if gnu:\n            return md_import_py_numeric_float(value) + \"B\"\n"
        "        return md_import_py_numeric_float(value) + \" Bytes\"\n"
        "    if md_import_py_nonfinite(value) != \"\":\n"
        "        rendered = str(value)\n"
        "        if pattern is not None:\n            rendered = md_import_py_percent_format(value, rendered, pattern)\n"
        "        return rendered + %s_suffix(%zu, binary, gnu)\n"
        "    for index in range(%zu):\n"
        "        unit = %s_unit(index, bits)\n"
        "        if index == %zu or magnitude < %s_boundary(index, bits):\n"
        "            return md_import_py_fixed_or_percent(base * (value / unit), max(0, places), pattern) + %s_suffix(index, binary, gnu)\n"
        "    return \"\"\n\n", name, name, name, count - 1, count, name, count - 1, name, name);
    md_buf_printf(code, "def %s_index(value: int, bits: bool) -> int:\n    if bits:\n", name);
    for (size_t i = 0; i + 1 < count && i < 5; ++i) {
        unsigned long long limit = 1ULL << (10 * (i + 2));
        md_buf_printf(code, "        if -%llu < value and value < %llu:\n            return %zu\n", limit, limit, i);
    }
    md_buf_printf(code, "        return %zu\n", count - 1 < 5 ? count - 1 : 5);
    unsigned long long limit = 1000;
    for (size_t i = 0; i + 1 < count && i < 5; ++i) {
        limit *= 1000;
        md_buf_printf(code, "    if -%llu < value and value < %llu:\n        return %zu\n", limit, limit, i);
    }
    md_buf_printf(code, "    return %zu\n\n"
        "def %s_int_output(value: int, binary: bool, gnu: bool, places: int, pattern: str | None) -> str:\n"
        "    bits = binary or gnu\n"
        "    base = 1000\n"
        "    if bits:\n        base = 1024\n"
        "    if -base < value and value < base:\n        return %s_float_output(value, binary, gnu, places, pattern)\n"
        "    index = %s_index(value, bits)\n"
        "    scaled = 0.0\n"
        "    if bits:\n        scaled = value / %s_unit(index, True)\n"
        "    else:\n"
        "        whole = str(value)\n"
        "        start = 0\n"
        "        if value < 0:\n            start = 1\n"
        "        scaled = md_import_py_decimal_float(md_import_py_digits(whole, start, len(whole)), -3 * (index + 2))\n"
        "        if value < 0:\n            scaled = -scaled\n"
        "    return md_import_py_fixed_or_percent(base * scaled, max(0, places), pattern) + %s_suffix(index, binary, gnu)\n\n"
        "def %s_text_output(value: str, binary: bool, gnu: bool, places: int, pattern: str | None) -> str:\n"
        "    form = md_import_py_numeric_form(value, 2)\n"
        "    if form == \"\":\n        return fail(\"ValueError: could not convert string to float\")\n"
        "    marker = md_import_py_format_marker(form, 101)\n"
        "    if marker < len(form):\n        return %s_float_output(md_import_py_format_float(form, marker), binary, gnu, places, pattern)\n"
        "    if pattern is not None:\n"
        "        huge = 1e308\n"
        "        binary_value = huge * 2.0\n"
        "        if form == \"-inf\":\n            binary_value = -binary_value\n"
        "        elif form == \"nan\":\n            binary_value = binary_value - binary_value\n"
        "        return %s_float_output(binary_value, binary, gnu, places, pattern)\n"
        "    if form == \"+inf\":\n        form = \"inf\"\n"
        "    return form + %s_suffix(%zu, binary, gnu)\n\n",
        count - 1 < 5 ? count - 1 : 5, name, name, name, name, name, name, name, name, name, count - 1);
    emit_integer_size(code, name, count);
    static const char *const types[][2] = {{"int", "int"}, {"float", "float"}, {"text", "str"}, {"bigint", "str"}};
    for (size_t i = 0; i < sizeof types / sizeof *types; ++i) {
        const char *suffix = types[i][0], *type = types[i][1];
        md_buf_printf(code,
            "def %s_%s(value: %s, binary: bool = False, gnu: bool = False, places: int = 1) -> str:\n"
            "    return %s_%s_output(value, binary, gnu, places, None)\n\n"
            "def %s_format_%s(value: %s, binary: bool = False, gnu: bool = False, format: str = \"%%.1f\", *, pattern: str | None = None) -> str:\n"
            "    if pattern is not None:\n        format = pattern\n"
            "    return %s_%s_output(value, binary, gnu, 1, format)\n\n",
            name, suffix, type, name, suffix, name, suffix, type, name, suffix);
    }
    return true;
}


static const char *const time_messages[] = {
    "today", "tomorrow", "yesterday", "a moment", "a second", "a minute", "an hour", "a day",
    "a month", "a year", "1 year, 1 month", "now", "%s from now", "%s ago", "%s and %s",
};
static const char *const time_plurals[][2] = {
    {"%d microsecond", "%d microseconds"}, {"%d millisecond", "%d milliseconds"},
    {"%d second", "%d seconds"}, {"%d minute", "%d minutes"}, {"%d hour", "%d hours"},
    {"%d day", "%d days"}, {"%d month", "%d months"}, {"%d year", "%d years"},
    {"1 year, %d day", "1 year, %d days"}, {"1 year, %d month", "1 year, %d months"},
};

static const char *translate_message(MdArena *arena, const MdImportCatalog *catalog, const char *text) {
    if (!catalog) return text;
    PyNode literal = {.kind = PY_Constant, .u.Constant = {.kind = PY_C_STR, .text = text, .size = strlen(text)}};
    return md_catalog_message(arena, catalog, NULL, &literal)->u.Constant.text;
}

static size_t placeholders(const char *text) {
    size_t count = 0;
    for (const char *p = text; *p; ++p) {
        if (*p != '%') continue;
        ++p;
        if (*p == 'd' || *p == 's') ++count;
        else if (*p != '%') return SIZE_MAX;
    }
    return count;
}

static void emit_message(MdBuf *code, MdArena *arena, const char *text, const char *source) {
    /* The scalar formatter supports the placeholders present in these routines. */
    if (placeholders(text) != placeholders(source)) text = source;
    const char *chunk = text;
    size_t index = 0;
    for (const char *p = text; *p; ++p) {
        if (*p != '%') continue;
        quote(code, md_strndup(arena, chunk, (size_t)(p - chunk)));
        ++p;
        if (*p == '%') md_buf_put(code, " + \"%\" + ");
        else md_buf_put(code, index++ == 0 ? " + first + " : " + second + ");
        chunk = p + 1;
    }
    quote(code, chunk);
    md_buf_putc(code, '\n');
}

const char *md_python_time_support(const ModuleSource *source) {
    MdArena *arena = source->arena;
    const char *separators = md_python_separator_code(source, "md_import_py_time", false);
    if (!separators) return NULL;
    const MdImportCatalogs *catalogs = source->catalogs;
    MdBuf code = {0};
    md_buf_put(&code, separators);
    const struct tm first_year = {.tm_year = -1899, .tm_mon = 0, .tm_mday = 1};
    char year_format[32];
    if (strftime(year_format, sizeof year_format, "%Y", &first_year) == 4) {
        md_buf_put(&code, "def md_import_py_time_year(year: int) -> str:\n    return md_import_py_time_pad(year, 4)\n\n");
    } else {
        md_buf_put(&code, "def md_import_py_time_year(year: int) -> str:\n    return str(year)\n\n");
    }
    for (size_t i = 0; i < catalogs->count; ++i) {
        const PluralRule *rule = plural_rule(arena, &catalogs->items[i]);
        if (rule) md_buf_printf(&code, "def md_import_py_time_plural_%zu(count: str) -> int:\n%s    return %zu\n\n",
                                i, rule->branches, rule->count - 1);
    }
    md_buf_put(&code, "def md_import_py_time_message(message: str, first: str, second: str, locale: str) -> str:\n");
    for (size_t i = 0; i < sizeof time_messages / sizeof *time_messages; ++i) {
        const char *key = time_messages[i];
        md_buf_printf(&code, "    if message == \"%s\":\n", key);
        for (size_t j = 0; j < catalogs->count; ++j) {
            const MdImportCatalog *catalog = &catalogs->items[j];
            const char *text = translate_message(arena, catalog, key);
            if (md_equal(text, key)) continue;
            md_buf_put(&code, "        if ");
            md_python_catalog_test(&code, catalog, "locale");
            md_buf_put(&code, ":\n            return ");
            emit_message(&code, arena, text, key);
        }
        md_buf_put(&code, "        return ");
        emit_message(&code, arena, key, key);
    }
    md_buf_put(&code, "    return message\n\n"
                      "def md_import_py_time_plural(message: str, number: int, first: str, locale: str) -> str:\n");
    for (size_t i = 0; i < catalogs->count; ++i) {
        const MdImportCatalog *catalog = &catalogs->items[i];
        const PluralRule *rule = plural_rule(arena, catalog);
        if (!rule) continue;
        md_buf_put(&code, "    if ");
        md_python_catalog_test(&code, catalog, "locale");
        md_buf_printf(&code, ":\n        form = md_import_py_time_plural_%zu(str(number))\n", i);
        for (size_t j = 0; j < sizeof time_plurals / sizeof *time_plurals; ++j) {
            const char *const *labels = time_plurals[j];
            bool condition = false;
            for (size_t k = 0; k < rule->count; ++k) {
                const char *text = md_catalog_plural_message(arena, catalog, labels[0], labels[1], k, NULL);
                if (!text) continue;
                if (!condition) {
                    md_buf_printf(&code, "        if message == \"%s\":\n", labels[0]);
                    condition = true;
                }
                md_buf_printf(&code, "            if form == %zu:\n                return ", k);
                emit_message(&code, arena, text, labels[0]);
            }
        }
        md_buf_put(&code, "        pass\n");
    }
    for (size_t j = 0; j < sizeof time_plurals / sizeof *time_plurals; ++j) {
        const char *const *labels = time_plurals[j];
        md_buf_printf(&code, "    if message == \"%s\":\n        if number == 1:\n            return ", labels[0]);
        emit_message(&code, arena, labels[0], labels[0]);
        md_buf_put(&code, "        return ");
        emit_message(&code, arena, labels[1], labels[1]);
    }
    md_buf_put(&code, "    return message\n\n");
    const char *result = md_buf_take(&code, arena);
    md_buf_free(&code);
    return result;
}

static const char *time_adapter(const ModuleSource *source, const PyNode *function, MdPythonNumberStyle *style) {
    const char *name = function->u.FunctionDef.name;
    const char *symbol = md_python_from_symbol(source, "_");
    if (!symbol || !md_equal(symbol, ".i18n._gettext")) return NULL;
    const PyNode *args = function->u.FunctionDef.args;
    if (!args->u.arguments.args.count || !md_equal(args->u.arguments.args.items[0]->u.arg.arg, "value") ||
        args->u.arguments.posonlyargs.count || args->u.arguments.kwonlyargs.count ||
        args->u.arguments.vararg || args->u.arguments.kwarg) return NULL;
    const MdMap *bindings = &source->bindings;
    if (md_map_has(bindings, "*")) return NULL;
    md_map_each(bindings, entry) {
        if (md_starts_with(entry->key, "md_import_py_") ||
            (md_starts_with(entry->key, name) && entry->key[strlen(name)] == '_')) return NULL;
    }
    MdArena *arena = source->arena;
    PyList body = function->u.FunctionDef.body;
    const char *plural = md_python_from_symbol(source, "_ngettext");
    const char *group = md_python_from_symbol(source, "intcomma");
    bool durations = plural && md_equal(plural, ".i18n._ngettext") && group && md_equal(group, ".number.intcomma");
    const char *translated = NULL;
    if (matches(arena, body, naturalday_pattern)) translated = md_format(arena,
        "def %s_relative(offset: int, date: str, locale: str) -> str:\n"
        "    return md_import_py_naturalday(offset, date, locale)\n\n"
        "def %s_date(year: int, month: int, day: int, today_year: int, today_month: int, today_day: int, date_style: int, locale: str) -> str:\n"
        "    offset = md_import_py_day_number(year, month, day) - md_import_py_day_number(today_year, today_month, today_day)\n"
        "    return md_import_py_naturalday(offset, md_import_py_time_date(year, month, day, date_style), locale)\n\n"
        "def %s_format_date(year: int, month: int, day: int, today_year: int, today_month: int, today_day: int, pattern: str, locale: str) -> str:\n"
        "    offset = md_import_py_day_number(year, month, day) - md_import_py_day_number(today_year, today_month, today_day)\n"
        "    return md_import_py_naturalday(offset, md_import_py_strftime(year, month, day, pattern), locale)\n\n"
        "def %s_text(value: str | None) -> str:\n    return str(value)\n\n", name, name, name, name);
    else if (matches(arena, body, naturaldate_pattern) && matching_function(source, "naturalday", naturalday_pattern) &&
             matching_function(source, "_abs_timedelta", abs_timedelta_pattern)) translated = md_format(arena,
        "def %s_date(year: int, month: int, day: int, today_year: int, today_month: int, today_day: int, locale: str) -> str:\n"
        "    offset = md_import_py_day_number(year, month, day) - md_import_py_day_number(today_year, today_month, today_day)\n"
        "    date_style = 0\n"
        "    if abs(offset) >= 153:\n        date_style = 1\n"
        "    return md_import_py_naturalday(offset, md_import_py_time_date(year, month, day, date_style), locale)\n\n"
        "def %s_text(value: str | None) -> str:\n    return str(value)\n\n", name, name);
    else if (durations && matches(arena, body, naturaldelta_pattern)) translated = md_format(arena,
        "def %s_parts(days: int, seconds: int, micros: int, months: bool, minimum: int, locale: str) -> str:\n"
        "    return md_import_py_duration_parts(days, seconds, micros, months, minimum, locale)\n\n"
        "def %s_seconds(value: float, months: bool, minimum: int, locale: str) -> str:\n"
        "    return md_import_py_duration_seconds(value, months, minimum, locale)\n\n"
        "def %s_text(value: str | None, months: bool, minimum: int, locale: str) -> str:\n"
        "    if minimum < 0 or minimum > 2:\n        return fail(\"ValueError: minimum unit is unsupported\")\n"
        "    if value is None:\n        return \"None\"\n"
        "    form = md_import_py_numeric_form(value, 3)\n"
        "    if form == \"\":\n        return value\n"
        "    if form == \"+inf\" or form == \"-inf\":\n        return fail(\"OverflowError: duration is outside the timedelta range\")\n"
        "    return %s_seconds(md_import_py_duration_text_number(form), months, minimum, locale)\n\n", name, name, name, name);
    else if (durations && matches(arena, body, naturaltime_pattern) &&
             matching_function(source, "naturaldelta", naturaldelta_pattern) &&
             matching_function(source, "_date_and_delta", date_and_delta_pattern) &&
             matching_function(source, "_convert_aware_datetime", convert_aware_datetime_pattern) &&
             matching_function(source, "_abs_timedelta", abs_timedelta_pattern)) translated = md_format(arena,
        "def %s_parts(days: int, seconds: int, micros: int, months: bool, minimum: int, locale: str) -> str:\n"
        "    return md_import_py_relative_time(md_import_py_duration_parts(days, seconds, micros, months, minimum, locale), days < 0, locale)\n\n"
        "def %s_seconds(value: float, future: bool, months: bool, minimum: int, locale: str) -> str:\n"
        "    if md_import_py_nonfinite(value) == \"nan\":\n        return \"nan\"\n"
        "    if value < -86399999913600.0 or value >= 86400000000000.0:\n"
        "        return fail(\"OverflowError: duration is outside the timedelta range\")\n"
        "    absolute = md_import_py_time_whole(abs(value))\n"
        "    delta = md_import_py_duration_delta(absolute // 86400, absolute %% 86400, 0, months, minimum, locale)\n"
        "    return md_import_py_relative_time(delta, future, locale)\n\n"
        "def %s_text(value: str | None, future: bool, months: bool, minimum: int, locale: str) -> str:\n"
        "    if value is None:\n        return \"None\"\n"
        "    form = md_import_py_numeric_form(value, 3)\n"
        "    if form == \"\":\n        return value\n"
        "    if form == \"+inf\" or form == \"-inf\":\n        return fail(\"OverflowError: duration is outside the timedelta range\")\n"
        "    return %s_seconds(md_import_py_duration_text_number(form), future, months, minimum, locale)\n\n",
        name, name, name, name);
    else if (durations && matches(arena, body, precisedelta_pattern) &&
             matching_function(source, "_date_and_delta", date_and_delta_pattern) &&
             matching_function(source, "_abs_timedelta", abs_timedelta_pattern) &&
             matching_function(source, "_quotient_and_remainder", quotient_and_remainder_pattern) &&
             matching_function(source, "_carry", carry_pattern) &&
             matching_function(source, "_suitable_minimum_unit", suitable_minimum_unit_pattern) &&
             matching_function(source, "_suppress_lower_units", suppress_lower_units_pattern)) translated = md_format(arena,
        "def %s_parts(days: int, seconds: int, micros: int, minimum: int, mask: int, places: int, locale: str) -> str:\n"
        "    return md_import_py_precise(days, seconds, micros, minimum, mask, places, None, locale)\n\n"
        "def %s_format_parts(days: int, seconds: int, micros: int, minimum: int, mask: int, pattern: str, locale: str) -> str:\n"
        "    return md_import_py_precise(days, seconds, micros, minimum, mask, 2, pattern, locale)\n\n"
        "def %s_seconds(value: float, minimum: int, mask: int, pattern: str, locale: str) -> str:\n"
        "    if md_import_py_nonfinite(value) == \"nan\":\n        return \"nan\"\n"
        "    if value < -86399999913600.0 or value >= 86400000000000.0:\n"
        "        return fail(\"OverflowError: duration is outside the timedelta range\")\n"
        "    whole = md_import_py_time_whole(abs(value))\n"
        "    return %s_format_parts(whole // 86400, whole %% 86400, 0, minimum, mask, pattern, locale)\n\n"
        "def %s_text(value: str | None, minimum: int, mask: int, pattern: str, locale: str) -> str:\n"
        "    if value is None:\n        return \"None\"\n"
        "    form = md_import_py_numeric_form(value, 3)\n"
        "    if form == \"\":\n        return value\n"
        "    if form == \"+inf\" or form == \"-inf\":\n        return fail(\"OverflowError: duration is outside the timedelta range\")\n"
        "    return %s_seconds(md_import_py_duration_text_number(form), minimum, mask, pattern, locale)\n\n",
        name, name, name, name, name, name);
    if (translated) *style = MD_PY_TIME;
    return translated;
}

static const char *locale_adapter(const ModuleSource *source, const PyNode *function, MdPythonNumberStyle *style) {
    const char *name = function->u.FunctionDef.name;
    if (!md_equal(name, "activate") && !md_equal(name, "deactivate")) return NULL;
    if (!md_map_get(&source->bindings, "_CURRENT") || !md_map_get(&source->bindings, "_TRANSLATIONS") ||
        md_map_has(&source->bindings, "*") || md_map_has(&source->bindings, md_format(source->arena, "%s_key", name))) return NULL;
    MdArena *arena = source->arena;
    if (md_equal(name, "deactivate")) {
        if (!matches(arena, function->u.FunctionDef.body, deactivate_pattern)) return NULL;
        *style = MD_PY_LOCALE;
        return "def deactivate_key() -> str:\n    return \"\"\n\n";
    }
    if (md_map_has(&source->bindings, "activate_available") || md_map_has(&source->bindings, "try_activate_key") ||
        !matches(arena, function->u.FunctionDef.body, activate_pattern)) return NULL;
    MdBuf code = {0};
    md_buf_put(&code, "def activate_available(locale: str | None = None) -> bool:\n"
                      "    if locale is None:\n        return True\n"
                      "    if utf8_byte(locale, 0) == 101 and utf8_byte(locale, 1) == 110:\n"
                      "        return True\n");
    for (size_t i = 0; i < source->catalogs->count; ++i) {
        md_buf_put(&code, "    if ");
        md_python_catalog_test(&code, &source->catalogs->items[i], "locale");
        md_buf_put(&code, ":\n        return True\n");
    }
    md_buf_put(&code, "    return False\n\n"
                      "def try_activate_key(locale: str | None = None) -> str | None:\n"
                      "    if locale is None:\n        return \"\"\n"
                      "    if utf8_byte(locale, 0) == 101 and utf8_byte(locale, 1) == 110:\n        return \"\"\n"
                      "    if activate_available(locale):\n        return locale\n"
                      "    return None\n\n"
                      "def activate_key(locale: str | None = None) -> str:\n"
                      "    selected = try_activate_key(locale)\n"
                      "    if selected is None:\n"
                      "        return fail(\"FileNotFoundError: no embedded catalog for \" + str(locale))\n"
                      "    return selected\n\n");
    const char *result = md_buf_take(&code, arena);
    md_buf_free(&code);
    *style = MD_PY_LOCALE;
    return result;
}

static const char *format_pattern(const PyNode *args, MdPythonNumberStyle *style) {
    PyList parameters = args->u.arguments.args, defaults = args->u.arguments.defaults;
    if (parameters.count == 1 && !defaults.count) {
        *style = MD_PY_NUMBER_FRACTION;
        return fractional_pattern;
    }
    if (parameters.count == 3 && defaults.count == 2) {
        *style = MD_PY_NUMBER_FORMAT;
        return metric_pattern;
    }
    if (parameters.count == 4 && defaults.count == 3) {
        *style = MD_PY_NUMBER_SIZE;
        return naturalsize_pattern;
    }
    if (parameters.count == 6 && defaults.count == 5) {
        *style = MD_PY_NUMBER_FORMAT;
        return clamp_pattern;
    }
    if (parameters.count != 2 || defaults.count != 1) return NULL;
    const char *parameter = parameters.items[1]->u.arg.arg;
    const PyNode *fallback = defaults.items[0];
    if (md_equal(parameter, "precision") && fallback->kind == PY_Constant &&
        fallback->u.Constant.kind == PY_C_INT && !fallback->u.Constant.big && fallback->u.Constant.integer == 2) {
        *style = MD_PY_NUMBER_SCIENTIFIC;
        return scientific_pattern;
    }
    if (md_equal(parameter, "ndigits") && fallback->kind == PY_Constant && fallback->u.Constant.kind == PY_C_NONE) {
        *style = MD_PY_NUMBER_LOCALIZED;
        return intcomma_pattern;
    }
    if (md_equal(parameter, "format") && literal_text(fallback) && md_equal(fallback->u.Constant.text, "%.1f")) {
        *style = MD_PY_NUMBER_LOCALIZED;
        return intword_pattern;
    }
    return NULL;
}

const char *md_python_format_adapter(const ModuleSource *source, const PyNode *function,
                                    MdPythonNumberStyle *style, const char **reason) {
    const PyNode *args = function->u.FunctionDef.args;
    const char *name = function->u.FunctionDef.name;
    const char *locale = locale_adapter(source, function, style);
    if (locale) return locale;
    const char *time = time_adapter(source, function, style);
    if (time) return time;
    if (args->u.arguments.args.count == 1 && md_equal(args->u.arguments.args.items[0]->u.arg.arg, "items") &&
        !args->u.arguments.defaults.count && !args->u.arguments.posonlyargs.count && !args->u.arguments.kwonlyargs.count &&
        !args->u.arguments.vararg && !args->u.arguments.kwarg && !md_map_has(&source->bindings, "*") &&
        !md_map_has(&source->bindings, "len") && !md_map_has(&source->bindings, "str") &&
        !md_map_has(&source->bindings, md_format(source->arena, "%s_append", name)) &&
        !md_map_has(&source->bindings, md_format(source->arena, "%s_finish", name)) &&
        matches(source->arena, function->u.FunctionDef.body, natural_list_pattern)) {
        *style = MD_PY_LIST;
        return md_format(source->arena,
            "def %s_push(items: str, item: str) -> str:\n"
            "    return md_import_py_list_push(items, item)\n\n"
            "def %s_join(items: str) -> str:\n"
            "    return md_import_py_list_render(items, \", \", \" and \")\n\n"
            "def %s_append(head: str, item: str, index: int) -> str:\n"
            "    if index == 0:\n        return item\n"
            "    return head + \", \" + item\n\n"
            "def %s_finish(head: str, last: str, count: int) -> str:\n"
            "    if count == 1:\n        return last\n"
            "    return head + \" and \" + last\n\n", name, name, name, name);
    }
    if (!args->u.arguments.args.count || args->u.arguments.posonlyargs.count ||
        args->u.arguments.kwonlyargs.count || args->u.arguments.vararg ||
        args->u.arguments.kwarg || !name_is(function->u.FunctionDef.returns, "str") ||
        !md_equal(args->u.arguments.args.items[0]->u.arg.arg, "value")) return NULL;
    MdPythonNumberStyle kind = MD_PY_NUMBER_NONE;
    const char *pattern = format_pattern(args, &kind);
    if (!pattern) return NULL;
    static const char *const reserved[] = {"*", "math", "re", "int", "float", "str", "isinstance", "enumerate", "callable", "format", "unwrap",
                                           "ValueError", "TypeError"};
    const MdMap *bindings = &source->bindings;
    for (size_t i = 0; i < sizeof reserved / sizeof *reserved; ++i) {
        if (md_map_has(bindings, reserved[i])) return NULL;
    }
    MdArena *arena = source->arena;
    md_map_each(bindings, entry) {
        if (md_starts_with(entry->key, "md_import_py_") ||
            (md_starts_with(entry->key, name) && entry->key[strlen(name)] == '_')) return NULL;
    }
    PyList body = function->u.FunctionDef.body;
    if (!matches(arena, body, pattern)) return NULL;
    if (kind == MD_PY_NUMBER_SIZE) {
        MdBuf code = {0};
        bool ok = emit_size(&code, source, name);
        const char *result = ok ? md_buf_take(&code, arena) : NULL;
        md_buf_free(&code);
        if (ok) *style = kind;
        else *reason = "the size suffix table needs read-only literal values";
        return result;
    }
    const PyNode *messages[3];
    PySyntaxError error = {0};
    const PyNode *special = py_parse_expression(arena, "_format_not_finite(float(value))", &error);
    if (!special || !md_python_nonfinite_messages(special, "value", bindings, messages)) {
        *reason = "the non-finite fallback needs to return known text";
        return NULL;
    }
    MdBuf code = {0};
    emit_special(&code, name, messages);
    bool ok = false;
    if (pattern == clamp_pattern) {
        emit_clamp(&code, name);
        ok = true;
    } else if (pattern == metric_pattern) {
        emit_metric(&code, name, arena);
        ok = true;
    } else if (kind == MD_PY_NUMBER_FRACTION) {
        emit_notation(&code, name, "md_import_py_fractional", false);
        ok = true;
    } else if (kind == MD_PY_NUMBER_SCIENTIFIC) {
        emit_scientific(&code, name, body.items[1]->u.Assign.value);
        emit_notation(&code, name, md_format(arena, "%s_finite", name), true);
        ok = true;
    } else if (pattern == intcomma_pattern) {
        const char *separators = md_python_separator_code(source, name, true);
        if (separators) {
            emit_grouping(&code, name, separators);
            ok = true;
        } else {
            *reason = "the relative i18n module needs read-only locale separator tables";
        }
    } else {
        Scale scales[32];
        size_t count = sizeof scales / sizeof *scales;
        if (!read_scales(source, scales, &count)) {
            *reason = "the magnitude and unit tables need to be read-only literals";
        } else if (emit_words(&code, source, name, scales, count, reason)) {
            emit_units(&code, name, scales, count);
            ok = true;
        }
    }
    const char *result = ok ? md_buf_take(&code, arena) : NULL;
    if (ok) *style = kind;
    md_buf_free(&code);
    return result;
}
