#include "import_python.h"

#include <inttypes.h>
#include <string.h>

typedef struct {
    const char *name;
    const PyNode *condition;
    PyList first, second;
} TextTable;

typedef struct {
    MdArena *arena;
    PyList parameters, defaults;
    const char *input, *math_name;
    MdMessageLiteral message;
    const void *context;
    const MdImportCatalog *catalog;
    int64_t bound;
    bool source_messages, decimal;
    TextTable table;
} IntegerPort;

static bool name_is(const PyNode *node, const char *name) {
    return node && node->kind == PY_Name && md_equal(node->u.Name.id, name);
}

static bool text_literal(const PyNode *node) {
    return node && node->kind == PY_Constant && node->u.Constant.kind == PY_C_STR &&
           !memchr(node->u.Constant.text, 0, node->u.Constant.size);
}

void md_python_put_text(MdBuf *out, const PyNode *node) {
    const PyConst *literal = &node->u.Constant;
    md_buf_putc(out, '"');
    for (size_t i = 0; i < literal->size; ++i) {
        switch (literal->text[i]) {
        case '\n': md_buf_put(out, "\\n"); break;
        case '\r': md_buf_put(out, "\\r"); break;
        case '\t': md_buf_put(out, "\\t"); break;
        case '\\': case '"': md_buf_putc(out, '\\');
            /* fall through */
        default: md_buf_putc(out, literal->text[i]); break;
        }
    }
    md_buf_putc(out, '"');
}

static bool integer_literal(const PyNode *node) {
    return node && node->kind == PY_Constant && node->u.Constant.kind == PY_C_INT && !node->u.Constant.big;
}

static const PyNode *single_argument(const PyNode *call) {
    return call && call->kind == PY_Call && call->u.Call.args.count == 1 && !call->u.Call.keywords.count
        ? call->u.Call.args.items[0] : NULL;
}

static bool simple_call(const PyNode *call, const char *callee, const char *arg) {
    return name_is(single_argument(call), arg) && name_is(call->u.Call.func, callee);
}

static const PyNode *only_statement(PyList list) {
    return list.count == 1 ? list.items[0] : NULL;
}

static const PyNode *assignment_name(const PyNode *node) {
    if (!node || node->kind != PY_Assign || node->u.Assign.targets.count != 1) return NULL;
    const PyNode *target = node->u.Assign.targets.items[0];
    return target->kind == PY_Name ? target : NULL;
}

/* Once the caller supplies an exact int64, float(value) is finite and int(value) is the same integer. */
static bool integer_prelude(PyList body, const char *input, const MdMap *bindings, const PyNode **nonfinite) {
    if (body.count < 3 || md_map_has(bindings, "*") || md_map_has(bindings, "float") ||
        md_map_has(bindings, "int") || md_map_has(bindings, "str") ||
        md_map_has(bindings, "TypeError") || md_map_has(bindings, "ValueError")) return false;
    const PyNode *import = body.items[0], *attempt = body.items[1];
    if (import->kind != PY_Import || import->u.Import.names.count != 1 || attempt->kind != PY_Try ||
        attempt->u.Try.body.count != 2 || attempt->u.Try.handlers.count != 1 ||
        attempt->u.Try.orelse.count || attempt->u.Try.finalbody.count) return false;
    const PyNode *alias = import->u.Import.names.items[0];
    const char *math_name = alias->u.alias.asname ? alias->u.alias.asname : alias->u.alias.name;
    if (!md_equal(alias->u.alias.name, "math") || md_equal(math_name, input) ||
        md_equal(math_name, "float") || md_equal(math_name, "int") || md_equal(math_name, "str") ||
        md_equal(math_name, "TypeError") || md_equal(math_name, "ValueError")) return false;

    const PyNode *test = attempt->u.Try.body.items[0], *assign = attempt->u.Try.body.items[1];
    if (test->kind != PY_If || test->u.If.orelse.count || !name_is(assignment_name(assign), input) ||
        !simple_call(assign->u.Assign.value, "int", input)) return false;
    const PyNode *unreachable = only_statement(test->u.If.body), *negated = test->u.If.test;
    if (!unreachable || unreachable->kind != PY_Return || negated->kind != PY_UnaryOp ||
        negated->u.UnaryOp.op != PY_Not) return false;
    const PyNode *call = negated->u.UnaryOp.operand, *arg = single_argument(call);
    if (!simple_call(arg, "float", input)) return false;
    const PyNode *callee = call->u.Call.func;
    if (callee->kind != PY_Attribute || !md_equal(callee->u.Attribute.attr, "isfinite") ||
        !name_is(callee->u.Attribute.value, math_name)) return false;

    const PyNode *handler = attempt->u.Try.handlers.items[0], *type = handler->u.ExceptHandler.type;
    const PyNode *fallback = only_statement(handler->u.ExceptHandler.body);
    if (!type || type->kind != PY_Tuple || type->u.List.elts.count != 2 || handler->u.ExceptHandler.name ||
        !fallback || fallback->kind != PY_Return || !simple_call(fallback->u.Return.value, "str", input)) return false;
    PyNode **exceptions = type->u.List.elts.items;
    *nonfinite = unreachable->u.Return.value;
    return (name_is(exceptions[0], "TypeError") && name_is(exceptions[1], "ValueError")) ||
           (name_is(exceptions[1], "TypeError") && name_is(exceptions[0], "ValueError"));
}

static bool math_call(const PyNode *node, const char *module, const char *method, const char *name) {
    if (!name_is(single_argument(node), name)) return false;
    const PyNode *callee = node->u.Call.func;
    return callee->kind == PY_Attribute && name_is(callee->u.Attribute.value, module) &&
           md_equal(callee->u.Attribute.attr, method);
}

static bool nonfinite_body(const PyNode *function, const PyNode **messages, const PyNode **fallback) {
    if (!function || function->kind != PY_FunctionDef || function->u.FunctionDef.decorator_list.count) return false;
    const PyNode *args = function->u.FunctionDef.args;
    if (args->u.arguments.args.count != 1 || args->u.arguments.defaults.count ||
        args->u.arguments.posonlyargs.count || args->u.arguments.kwonlyargs.count ||
        args->u.arguments.vararg || args->u.arguments.kwarg) return false;
    const char *value = args->u.arguments.args.items[0]->u.arg.arg;
    PyList body = function->u.FunctionDef.body;
    if (body.count && body.items[0]->kind == PY_Expr && text_literal(body.items[0]->u.Expr.value)) {
        ++body.items;
        --body.count;
    }
    if (body.count != 5 || body.items[0]->kind != PY_Import || body.items[0]->u.Import.names.count != 1) return false;
    const PyNode *alias = body.items[0]->u.Import.names.items[0];
    if (!md_equal(alias->u.alias.name, "math")) return false;
    const char *module = alias->u.alias.asname ? alias->u.alias.asname : alias->u.alias.name;
    if (md_equal(module, value)) return false;
    for (size_t i = 0; i < 3; ++i) {
        const PyNode *branch = body.items[i + 1];
        if (branch->kind != PY_If || branch->u.If.orelse.count) return false;
        const PyNode *test = branch->u.If.test, *answer = only_statement(branch->u.If.body);
        if (!answer || answer->kind != PY_Return || !text_literal(answer->u.Return.value)) return false;
        if (!i) {
            if (!math_call(test, module, "isnan", value)) return false;
        } else {
            if (test->kind != PY_BoolOp || test->u.BoolOp.op != PY_And || test->u.BoolOp.values.count != 2 ||
                !math_call(test->u.BoolOp.values.items[0], module, "isinf", value)) return false;
            const PyNode *sign = test->u.BoolOp.values.items[1];
            if (sign->kind != PY_Compare || sign->u.Compare.comparators.count != 1 ||
                sign->u.Compare.ops[0] != (i == 1 ? PY_Lt : PY_Gt) ||
                !name_is(sign->u.Compare.left, value) || !integer_literal(sign->u.Compare.comparators.items[0]) ||
                sign->u.Compare.comparators.items[0]->u.Constant.integer != 0) return false;
        }
        messages[i] = answer->u.Return.value;
    }
    if (body.items[4]->kind != PY_Return || !text_literal(body.items[4]->u.Return.value)) return false;
    if (fallback) *fallback = body.items[4]->u.Return.value;
    return true;
}

/* Preserve the source's non-finite messages without requiring a floating-point formatter at run time. */
bool md_python_nonfinite_messages(const PyNode *result, const char *input, const MdMap *bindings,
                                 const PyNode **messages) {
    if (text_literal(result)) {
        messages[0] = messages[1] = messages[2] = result;
        return true;
    }
    if (!simple_call(single_argument(result), "float", input) || result->u.Call.func->kind != PY_Name) return false;
    const PyNode *function = md_map_get(bindings, result->u.Call.func->u.Name.id);
    return nonfinite_body(function, messages, NULL);
}

const char *md_python_nonfinite_function(const ModuleSource *source, const PyNode *function) {
    const PyNode *messages[3], *fallback;
    if (!nonfinite_body(function, messages, &fallback) || md_map_has(&source->bindings, "*") ||
        md_map_has(&source->bindings, "float") || md_map_has(&source->bindings, "str") ||
        !name_is(function->u.FunctionDef.returns, "str")) return NULL;
    const PyNode *arg = function->u.FunctionDef.args->u.arguments.args.items[0];
    const char *input = arg->u.arg.arg;
    if (!name_is(arg->u.arg.annotation, "float") || md_starts_with(input, "md_import_py_")) return NULL;
    md_map_each(&source->bindings, entry) {
        if (md_starts_with(entry->key, "md_import_py_")) return NULL;
    }
    MdBuf code = {0};
    md_buf_printf(&code, "def %s(%s: float) -> str:\n"
                         "    md_import_py_kind = md_import_py_nonfinite(%s)\n",
                  function->u.FunctionDef.name, input, input);
    static const char *const forms[] = {"nan", "-inf", "+inf"};
    for (size_t i = 0; i < sizeof forms / sizeof *forms; ++i) {
        md_buf_printf(&code, "    if md_import_py_kind == \"%s\":\n        return ", forms[i]);
        md_python_put_text(&code, messages[i]);
        md_buf_putc(&code, '\n');
    }
    md_buf_put(&code, "    return ");
    md_python_put_text(&code, fallback);
    const char *result = md_buf_take(&code, source->arena);
    md_buf_free(&code);
    return result;
}

static bool parameter(const IntegerPort *port, const PyNode *node, size_t first) {
    for (size_t i = first; i < port->parameters.count; ++i) {
        if (name_is(node, port->parameters.items[i]->u.arg.arg)) return true;
    }
    return false;
}

static PyList literal_tuple(IntegerPort *port, const PyNode *tuple, const char *local_name) {
    if (tuple->kind != PY_Tuple || !tuple->u.List.elts.count) return (PyList){0};
    PyList entries = {.count = tuple->u.List.elts.count};
    entries.items = md_alloc(port->arena, entries.count * sizeof *entries.items);
    for (size_t i = 0; i < entries.count; ++i) {
        const PyNode *entry = tuple->u.List.elts.items[i];
        if (!text_literal(entry)) {
            if (entry->kind != PY_Call || parameter(port, entry->u.Call.func, 0) ||
                name_is(entry->u.Call.func, port->math_name) ||
                (local_name && name_is(entry->u.Call.func, local_name))) return (PyList){0};
            entry = port->message(port->context, entry, port->catalog);
            if (!text_literal(entry)) return (PyList){0};
            port->source_messages = true;
        }
        entries.items[i] = (PyNode *)entry;
    }
    return entries;
}

static bool same_table(PyList first, PyList second) {
    if (first.count != second.count) return false;
    for (size_t i = 0; i < first.count; ++i) {
        const PyConst *a = &first.items[i]->u.Constant, *b = &second.items[i]->u.Constant;
        if (a->size != b->size || memcmp(a->text, b->text, a->size) != 0) return false;
    }
    return true;
}

static bool select_table(IntegerPort *port, const PyNode *node) {
    if (node->kind != PY_If) return false;
    const PyNode *first = only_statement(node->u.If.body), *second = only_statement(node->u.If.orelse);
    const PyNode *target = assignment_name(first);
    if (!target || !name_is(assignment_name(second), target->u.Name.id) || parameter(port, target, 0) ||
        name_is(target, "str") || name_is(target, "int") || name_is(target, "float") ||
        name_is(target, "TypeError") || name_is(target, "ValueError")) return false;
    const PyNode *test = node->u.If.test;
    if (test->kind != PY_Compare || test->u.Compare.comparators.count != 1 ||
        test->u.Compare.ops[0] != PY_Eq || !parameter(port, test->u.Compare.left, 1) ||
        !text_literal(test->u.Compare.comparators.items[0])) return false;

    const char *local_name = target->u.Name.id;
    PyList a = literal_tuple(port, first->u.Assign.value, local_name);
    PyList b = literal_tuple(port, second->u.Assign.value, local_name);
    if (!a.count || !b.count) return false;
    port->table = (TextTable){target->u.Name.id, same_table(a, b) ? NULL : test, a, b};
    return true;
}

static int64_t modulus(const IntegerPort *port, const PyNode *node) {
    if (node->kind != PY_BinOp || node->u.BinOp.op != PY_Mod ||
        !name_is(node->u.BinOp.left, port->input) || !integer_literal(node->u.BinOp.right)) return 0;
    int64_t divisor = node->u.BinOp.right->u.Constant.integer;
    if (port->decimal && divisor > INT64_MAX / 10) return 0;
    return divisor;
}

static int64_t guarded_bound(const IntegerPort *port, const PyNode *test) {
    if (test->kind != PY_UnaryOp || test->u.UnaryOp.op != PY_Not) return 0;
    const PyNode *range = test->u.UnaryOp.operand;
    if (range->kind != PY_Compare || range->u.Compare.comparators.count != 2 ||
        range->u.Compare.ops[0] != PY_LtE || range->u.Compare.ops[1] != PY_Lt ||
        !integer_literal(range->u.Compare.left) || range->u.Compare.left->u.Constant.integer != 0 ||
        !name_is(range->u.Compare.comparators.items[0], port->input) ||
        !integer_literal(range->u.Compare.comparators.items[1])) return 0;
    return range->u.Compare.comparators.items[1]->u.Constant.integer;
}

static bool emit_condition(IntegerPort *port, MdBuf *out, const PyNode *test) {
    int64_t bound = guarded_bound(port, test);
    if (bound > 0) {
        if (port->decimal) md_buf_printf(out, "not md_import_py_decimal_below(%s, %" PRId64 ")", port->input, bound);
        else md_buf_put(out, py_unparse(port->arena, test));
        return true;
    }
    if (test->kind != PY_Compare || test->u.Compare.comparators.count != 1 || test->u.Compare.ops[0] != PY_In ||
        (!name_is(test->u.Compare.left, port->input) && modulus(port, test->u.Compare.left) <= 0)) return false;
    const PyNode *tuple = test->u.Compare.comparators.items[0];
    if (tuple->kind != PY_Tuple || !tuple->u.List.elts.count) return false;
    const char *subject = py_unparse(port->arena, test->u.Compare.left);
    bool raw_text = port->decimal && name_is(test->u.Compare.left, port->input);
    if (port->decimal && !raw_text) {
        subject = md_format(port->arena, "md_import_py_decimal_mod(%s, %" PRId64 ")",
                            port->input, modulus(port, test->u.Compare.left));
    }
    for (size_t i = 0; i < tuple->u.List.elts.count; ++i) {
        const PyNode *item = tuple->u.List.elts.items[i];
        if (!integer_literal(item)) return false;
        if (raw_text) md_buf_printf(out, "%s%s == \"%s\"", i ? " or " : "", subject, item->u.Constant.digits);
        else md_buf_printf(out, "%s%s == %s", i ? " or " : "", subject, item->u.Constant.digits);
    }
    return true;
}

static bool emit_return(IntegerPort *port, MdBuf *out, const char *indent, const PyNode *value,
                        const PyNode *lookup, const PyNode *selected) {
    md_buf_printf(out, "%sreturn ", indent);
    if (value == lookup && lookup) value = selected;
    if (port->decimal && simple_call(value, "str", port->input)) {
        md_buf_printf(out, "%s\n", port->input);
        return true;
    }
    if (text_literal(value)) {
        md_python_put_text(out, value);
        md_buf_putc(out, '\n');
        return true;
    }
    if (simple_call(value, "str", port->input)) {
        md_buf_printf(out, "%s\n", py_unparse(port->arena, value));
        return true;
    }
    if (!value || value->kind != PY_JoinedStr || !value->u.JoinedStr.values.count) return false;
    PyList parts = value->u.JoinedStr.values;
    for (size_t i = 0; i < parts.count; ++i) {
        const PyNode *part = parts.items[i];
        if (i) md_buf_put(out, " + ");
        if (text_literal(part)) md_python_put_text(out, part);
        else if (part->kind == PY_FormattedValue && part->u.FormattedValue.conversion == -1 &&
                 !part->u.FormattedValue.format_spec) {
            const PyNode *term = part->u.FormattedValue.value;
            if (term == lookup) md_python_put_text(out, selected);
            else if (port->decimal && name_is(term, port->input)) md_buf_put(out, port->input);
            else if (parameter(port, term, 0)) md_buf_printf(out, "str(%s)", term->u.Name.id);
            else return false;
        } else return false;
    }
    md_buf_putc(out, '\n');
    return true;
}

static bool emit_index(IntegerPort *port, MdBuf *out, const char *indent, const PyNode *value,
                       const PyNode *lookup, PyList entries) {
    const PyNode *index = lookup->u.Subscript.slice;
    if (integer_literal(index)) {
        int64_t i = index->u.Constant.integer;
        return i >= 0 && (uint64_t)i < entries.count && emit_return(port, out, indent, value, lookup, entries.items[i]);
    }
    bool input_index = name_is(index, port->input);
    int64_t bound = input_index ? port->bound : modulus(port, index);
    if (bound <= 0 || (uint64_t)bound > entries.count) return false;
    const char *at = py_unparse(port->arena, index), *inner = md_format(port->arena, "%s    ", indent);
    if (port->decimal && !input_index) {
        md_buf_printf(out, "%smd_import_slot = md_import_py_decimal_mod(%s, %" PRId64 ")\n",
                      indent, port->input, bound);
        at = "md_import_slot";
    }
    for (int64_t i = 0; i + 1 < bound; ++i) {
        if (port->decimal && input_index) md_buf_printf(out, "%sif %s == \"%" PRId64 "\":\n", indent, at, i);
        else md_buf_printf(out, "%sif %s == %" PRId64 ":\n", indent, at, i);
        if (!emit_return(port, out, inner, value, lookup, entries.items[i])) return false;
    }
    return emit_return(port, out, indent, value, lookup, entries.items[bound - 1]);
}

static bool lower_return(IntegerPort *port, MdBuf *out, const char *indent, const PyNode *statement) {
    if (!statement || statement->kind != PY_Return || !statement->u.Return.value) return false;
    const PyNode *value = statement->u.Return.value, *lookup = value->kind == PY_Subscript ? value : NULL;
    if (value->kind == PY_JoinedStr) {
        PyList parts = value->u.JoinedStr.values;
        for (size_t i = 0; i < parts.count; ++i) {
            const PyNode *part = parts.items[i];
            if (part->kind == PY_FormattedValue && part->u.FormattedValue.value->kind == PY_Subscript) {
                if (lookup) return false;
                lookup = part->u.FormattedValue.value;
            }
        }
    }
    if (!lookup) return emit_return(port, out, indent, value, NULL, NULL);
    const PyNode *source = lookup->u.Subscript.value;
    if (!port->table.name || !name_is(source, port->table.name)) {
        PyList table = literal_tuple(port, source, port->table.name);
        return table.count && emit_index(port, out, indent, value, lookup, table);
    }
    if (!port->table.condition) return emit_index(port, out, indent, value, lookup, port->table.first);
    const char *inner = md_format(port->arena, "%s    ", indent);
    const PyNode *condition = port->table.condition;
    md_buf_printf(out, "%sif %s == ", indent, condition->u.Compare.left->u.Name.id);
    md_python_put_text(out, condition->u.Compare.comparators.items[0]);
    md_buf_put(out, ":\n");
    if (!emit_index(port, out, inner, value, lookup, port->table.first)) return false;
    md_buf_printf(out, "%selse:\n", indent);
    return emit_index(port, out, inner, value, lookup, port->table.second);
}

static bool lower_body(IntegerPort *port, MdBuf *out, PyList body, const char *indent) {
    if (body.count && select_table(port, body.items[0])) {
        ++body.items;
        --body.count;
    }
    for (size_t i = 0; i < body.count; ++i) {
        const PyNode *statement = body.items[i];
        if (statement->kind == PY_Return && i + 1 == body.count) {
            return lower_return(port, out, indent, statement);
        }
        if (statement->kind != PY_If || statement->u.If.orelse.count) return false;
        md_buf_printf(out, "%sif ", indent);
        if (!emit_condition(port, out, statement->u.If.test)) return false;
        md_buf_put(out, ":\n");
        if (!lower_return(port, out, md_format(port->arena, "%s    ", indent), only_statement(statement->u.If.body))) return false;
        int64_t bound = guarded_bound(port, statement->u.If.test);
        if (bound > 0 && (!port->bound || bound < port->bound)) port->bound = bound;
    }
    return false;
}

static void text_parameters(MdBuf *signature, PyList parameters, PyList defaults) {
    size_t first_default = parameters.count - defaults.count;
    for (size_t i = 1; i < parameters.count; ++i) {
        md_buf_printf(signature, ", %s: str", parameters.items[i]->u.arg.arg);
        if (i >= first_default) {
            md_buf_put(signature, " = ");
            md_python_put_text(signature, defaults.items[i - first_default]);
        }
    }
}

static const char *extended_adapter(IntegerPort *base, PyList body, const MdMap *bindings, const char *name,
                                    const MdImportCatalogs *catalogs, const PyNode **messages) {
    static const char *const suffixes[] = {"_int_locale", "_float", "_text", "_decimal", "_normalized"};
    MdArena *arena = base->arena;
    for (size_t i = 0; i < sizeof suffixes / sizeof *suffixes; ++i) {
        if (md_map_has(bindings, md_format(arena, "%s%s", name, suffixes[i]))) return NULL;
    }
    md_map_each(bindings, entry) {
        if (md_starts_with(entry->key, "md_import_py_")) return NULL;
    }
    MdBuf tail = {0}, arguments = {0}, code = {0};
    text_parameters(&tail, base->parameters, base->defaults);
    for (size_t i = 0; i < base->parameters.count; ++i) {
        const char *parameter_name = base->parameters.items[i]->u.arg.arg;
        if (md_starts_with(parameter_name, "md_import_")) goto rejected;
        if (i) {
            md_buf_printf(&arguments, ", %s", parameter_name);
        }
    }
    const char *typed = tail.data ? tail.data : "", *args = arguments.data ? arguments.data : "";
    const char *value = base->input;
    md_buf_printf(&code, "# Signed 64-bit integer entry point using source messages.\n"
                  "def %s_int(%s: int%s) -> str:\n"
                  "    return %s_int_locale(%s%s, \"\")\n\n"
                  "def %s_int_locale(%s: int%s, md_import_locale: str = \"\") -> str:\n"
                  "    return %s_decimal(str(%s)%s, md_import_locale)\n\n"
                  "def %s_float(%s: float%s, md_import_locale: str = \"\") -> str:\n"
                  "    return %s_normalized(md_import_py_numeric_float(%s)%s, md_import_locale)\n\n"
                  "def %s_text(%s: str%s, md_import_locale: str = \"\") -> str:\n"
                  "    md_import_form = md_import_py_numeric_text(%s)\n"
                  "    if md_import_form == \"\":\n"
                  "        return %s\n"
                  "    return %s_normalized(md_import_form%s, md_import_locale)\n\n",
                  name, value, typed, name, value, args,
                  name, value, typed, name, value, args,
                  name, value, typed, name, value, args,
                  name, value, typed, value, value, name, args);
    md_buf_printf(&code, "def %s_normalized(%s: str%s, md_import_locale: str = \"\") -> str:\n", name, value, typed);
    static const char *const forms[] = {"nan", "-inf", "+inf"};
    for (size_t i = 0; i < sizeof forms / sizeof *forms; ++i) {
        md_buf_printf(&code, "    if %s == \"%s\":\n        return ", value, forms[i]);
        md_python_put_text(&code, messages[i]);
        md_buf_putc(&code, '\n');
    }
    md_buf_printf(&code, "    return %s_decimal(%s%s, md_import_locale)\n\n"
                  "def %s_decimal(%s: str%s, md_import_locale: str = \"\") -> str:\n",
                  name, value, args, name, value, typed);

    for (size_t i = 0; i < catalogs->count; ++i) {
        IntegerPort local = *base;
        local.catalog = &catalogs->items[i];
        local.decimal = true;
        md_buf_put(&code, "    if ");
        md_python_catalog_test(&code, local.catalog, "md_import_locale");
        md_buf_put(&code, ":\n");
        if (!lower_body(&local, &code, body, "        ")) goto rejected;
    }
    IntegerPort fallback = *base;
    fallback.decimal = true;
    if (!lower_body(&fallback, &code, body, "    ")) goto rejected;
    base->source_messages = fallback.source_messages;
    const char *result = md_buf_take(&code, arena);
    md_buf_free(&tail);
    md_buf_free(&arguments);
    md_buf_free(&code);
    return result;

rejected:
    md_buf_free(&tail);
    md_buf_free(&arguments);
    md_buf_free(&code);
    return NULL;
}

MdIntegerAdapter md_python_integer_adapter(MdArena *arena, const PyNode *function, const MdMap *bindings,
                                          MdMessageLiteral message, const void *context,
                                          const MdImportCatalogs *catalogs) {
    MdIntegerAdapter result = {0};
    const PyNode *arguments = function->u.FunctionDef.args;
    PyList params = arguments->u.arguments.args, body = function->u.FunctionDef.body;
    if (!params.count || arguments->u.arguments.defaults.count >= params.count || arguments->u.arguments.vararg ||
        arguments->u.arguments.kwarg || arguments->u.arguments.posonlyargs.count || arguments->u.arguments.kwonlyargs.count ||
        !name_is(function->u.FunctionDef.returns, "str")) return result;
    for (size_t i = 0; i < params.count; ++i) {
        const char *name = params.items[i]->u.arg.arg;
        if ((i && !name_is(params.items[i]->u.arg.annotation, "str")) ||
            md_equal(name, "float") || md_equal(name, "int") || md_equal(name, "str") ||
            md_equal(name, "TypeError") || md_equal(name, "ValueError")) return result;
    }
    PyList defaults = arguments->u.arguments.defaults;
    for (size_t i = 0; i < defaults.count; ++i) {
        if (!text_literal(defaults.items[i])) return result;
    }

    const char *input = params.items[0]->u.arg.arg;
    const char *name = md_format(arena, "%s_int", function->u.FunctionDef.name);
    const PyNode *nonfinite = NULL;
    if (md_map_has(bindings, name) || !integer_prelude(body, input, bindings, &nonfinite)) return result;
    /* The local math alias must not replace any input consumed after the prelude. */
    const PyNode *alias = body.items[0]->u.Import.names.items[0];
    const char *math_name = alias->u.alias.asname ? alias->u.alias.asname : alias->u.alias.name;
    for (size_t i = 1; i < params.count; ++i) {
        if (md_equal(math_name, params.items[i]->u.arg.arg)) return result;
    }
    body.items += 2;
    body.count -= 2;

    MdBuf code = {0}, signature = {0};
    md_buf_printf(&signature, "%s(%s: int", name, input);
    text_parameters(&signature, params, defaults);
    md_buf_putc(&signature, ')');
    md_buf_printf(&code, "def %s -> str:\n", signature.data);
    IntegerPort port = {.arena = arena, .parameters = params, .defaults = defaults, .input = input, .math_name = math_name,
                        .message = message, .context = context};
    const PyNode *messages[3];
    if (md_python_nonfinite_messages(nonfinite, input, bindings, messages)) {
        const char *extended = extended_adapter(&port, body, bindings, function->u.FunctionDef.name, catalogs, messages);
        if (extended) result = (MdIntegerAdapter){extended, md_buf_take(&signature, arena), port.source_messages, true};
    }
    if (!result.code && lower_body(&port, &code, body, "    ")) {
        const char *note = port.source_messages ? "# Text uses the configured source messages.\n" : "";
        result = (MdIntegerAdapter){md_format(arena, "# Signed 64-bit integer inputs.\n%s%s",
                                             note, code.data),
                                    md_buf_take(&signature, arena), port.source_messages, false};
    }
    md_buf_free(&code);
    md_buf_free(&signature);
    return result;
}
