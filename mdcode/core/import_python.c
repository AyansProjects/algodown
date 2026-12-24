#include "import_python.h"

#include "pyast.h"
#include "frontend.h"
#include "driver.h"
#include "host.h"
#include "source.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

typedef MD_VEC(const char *) Paths;

typedef struct {
    MdArena *arena;
    const char *root, *relative;
    Paths *files;
    bool ok;
} Directory;

static bool io_error(const char *path) {
    int error = errno;
    fprintf(stderr, "%s: error: %s\n", path, strerror(error));
    errno = error;
    return false;
}

static void collect_path(const char *name, void *data) {
    Directory *directory = data;
    if (!directory->ok || name[0] == '.' || md_equal(name, "__pycache__")) return;
    MdArena *arena = directory->arena;
    const char *relative = *directory->relative ? md_format(arena, "%s/%s", directory->relative, name)
                                                : md_strdup(arena, name);
    const char *path = md_format(arena, "%s/%s", directory->root, relative);
    switch (md_host_path_kind(path)) {
    case MD_PATH_ERROR:
        directory->ok = io_error(path);
        break;
    case MD_PATH_DIRECTORY: {
        Directory child = *directory;
        child.relative = relative;
        if (!md_host_list(path, collect_path, &child)) directory->ok = io_error(path);
        else directory->ok = child.ok;
        break;
    }
    case MD_PATH_FILE:
        if (md_ends_with(name, ".py")) md_vec_push(directory->files, relative);
        break;
    case MD_PATH_OTHER:
        break;
    }
}

static int compare_paths(const void *left, const void *right) {
    const char *const *a = left;
    const char *const *b = right;
    return strcmp(*a, *b);
}

static const char *basename_of(const char *path) {
    const char *name = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/'
#if defined(_WIN32)
            || *p == '\\'
#endif
        ) name = p + 1;
    }
    return name;
}

static bool write_output(const char *path, const MdBuf *contents) {
    size_t parent_length = (size_t)(strrchr(path, '/') - path);
    char *parent = md_xmalloc(parent_length + 1);
    memcpy(parent, path, parent_length);
    parent[parent_length] = '\0';
    bool ok = md_host_directory(parent);
    int error = errno;
    free(parent);
    if (!ok) {
        errno = error;
        return io_error(path);
    }

    size_t capacity = strlen(path) + sizeof ".XXXXXX";
    char *temporary = md_xmalloc(capacity);
    snprintf(temporary, capacity, "%s.XXXXXX", path);
    FILE *file = md_host_stage(temporary);
    if (!file) {
        ok = io_error(path);
    } else {
        ok = !contents->length || fwrite(contents->data, 1, contents->length, file) == contents->length;
        if (fclose(file) != 0) ok = false;
        if (ok) ok = md_host_replace(temporary, path);
        if (!ok) {
            io_error(path);
            md_host_discard(temporary);
        }
    }
    free(temporary);
    return ok;
}

static bool read_python(const char *path, MdBuf *source) {
    FILE *file = md_host_open_input(path);
    if (!file) return io_error(path);
    char bytes[8192];
    size_t count;
    while ((count = fread(bytes, 1, sizeof bytes, file)) != 0) md_buf_putn(source, bytes, count);
    bool ok = !ferror(file);
    if (fclose(file) != 0) ok = false;
    return ok || io_error(path);
}

static bool utf8_cookie(const char *source) {
    for (int line = 0; line < 2; ++line) {
        const char *end = strchr(source, '\n');
        if (!end) end = source + strlen(source);
        const char *comment = source;
        while (comment < end && md_space(*comment)) ++comment;
        if (comment < end && *comment != '#') return true;
        for (const char *p = comment; end - p >= 7; ++p) {
            if (memcmp(p, "coding", 6) != 0 || (p[6] != ':' && p[6] != '=')) continue;
            const char *start = p + 7;
            while (start < end && md_space(*start)) ++start;
            size_t length = 0;
            while (start + length < end && (md_word(start[length]) || start[length] == '-' || start[length] == '.')) {
                ++length;
            }
            return (length == 5 && (md_istarts_with(start, "utf-8") || md_istarts_with(start, "utf_8"))) ||
                   (length == 4 && md_istarts_with(start, "utf8"));
        }
        if (!*end) break;
        source = end + 1;
    }
    return true;
}

static PyNode *parse_python(MdArena *arena, const MdBuf *source, PySyntaxError *error) {
    const char *bytes = source->data ? source->data : "";
    size_t size = source->length;
    if (memchr(bytes, '\0', size) || md_invalid_utf8((const unsigned char *)bytes, size) != SIZE_MAX) {
        *error = (PySyntaxError){"expected UTF-8 Python source without NUL bytes", 1, 1};
        return NULL;
    }
    if (size >= 3 && memcmp(bytes, "\xef\xbb\xbf", 3) == 0) {
        bytes += 3;
        size -= 3;
    }
    char *normalized = md_alloc(arena, size + 1);
    size_t at = 0;
    for (size_t i = 0; i < size; ++i) {
        if (bytes[i] == '\r') {
            normalized[at++] = '\n';
            if (i + 1 < size && bytes[i + 1] == '\n') ++i;
        } else {
            normalized[at++] = bytes[i];
        }
    }
    if (!utf8_cookie(normalized)) {
        *error = (PySyntaxError){"only UTF-8 source encodings are supported", 1, 1};
        return NULL;
    }
    return py_parse(arena, normalized, error);
}

static bool string_literal(const PyNode *node) {
    return node && node->kind == PY_Constant && node->u.Constant.kind == PY_C_STR;
}

static bool string_is(const PyNode *node, const char *text) {
    return string_literal(node) && node->u.Constant.size == strlen(text) &&
           memcmp(node->u.Constant.text, text, strlen(text)) == 0;
}

static bool name_is(const PyNode *node, const char *name) {
    return node && node->kind == PY_Name && md_equal(node->u.Name.id, name);
}

static bool attribute_is(const PyNode *node, const char *name) {
    return node && node->kind == PY_Attribute && md_equal(node->u.Attribute.attr, name);
}

static bool docstring(const PyNode *node) {
    return node->kind == PY_Expr && node->u.Expr.value->kind == PY_Constant &&
           node->u.Expr.value->u.Constant.kind == PY_C_STR;
}

static bool future_annotations(const PyNode *node) {
    return node->kind == PY_ImportFrom && !node->u.ImportFrom.level && node->u.ImportFrom.module &&
           md_equal(node->u.ImportFrom.module, "__future__") && node->u.ImportFrom.names.count == 1 &&
           md_equal(node->u.ImportFrom.names.items[0]->u.alias.name, "annotations") &&
           !node->u.ImportFrom.names.items[0]->u.alias.asname;
}

static bool script_guard(const PyNode *node) {
    if (node->kind != PY_If || node->u.If.orelse.count) return false;
    const PyNode *test = node->u.If.test;
    return test->kind == PY_Compare && test->u.Compare.comparators.count == 1 && test->u.Compare.ops[0] == PY_Eq &&
           name_is(test->u.Compare.left, "__name__") && string_is(test->u.Compare.comparators.items[0], "__main__");
}

static const char *const builtin_names[] = {
    "print", "range", "len", "str", "int", "float", "bool", "abs", "min", "max", "round",
    "parallel_range", "utf8_byte", "utf8_char", "fail"
};

static bool builtin(const char *name) {
    for (size_t i = 0; i < sizeof builtin_names / sizeof *builtin_names; ++i) {
        if (md_equal(name, builtin_names[i])) return true;
    }
    return false;
}

static bool scalar_annotation(const PyNode *node, const MdMap *bindings) {
    return (name_is(node, "int") || name_is(node, "float") || name_is(node, "bool") || name_is(node, "str")) &&
           !md_map_has(bindings, node->u.Name.id);
}

static bool none_annotation(const PyNode *node) {
    return node && node->kind == PY_Constant && node->u.Constant.kind == PY_C_NONE;
}

static bool scalar_or_optional_annotation(const PyNode *node, const MdMap *bindings) {
    if (scalar_annotation(node, bindings) || none_annotation(node)) return true;
    if (!node || node->kind != PY_BinOp || node->u.BinOp.op != PY_BitOr) return false;
    const PyNode *left = node->u.BinOp.left;
    const PyNode *right = node->u.BinOp.right;
    return (scalar_annotation(left, bindings) && none_annotation(right)) ||
           (none_annotation(left) && scalar_annotation(right, bindings));
}

static bool value_annotation(const PyNode *node, const MdMap *bindings, unsigned depth) {
    if (scalar_or_optional_annotation(node, bindings)) return true;
    if (depth >= 128 || !node || node->kind != PY_Subscript ||
        !name_is(node->u.Subscript.value, "tuple") || md_map_has(bindings, "tuple") ||
        md_map_has(bindings, "*")) return false;
    const PyNode *items = node->u.Subscript.slice;
    if (items->kind != PY_Tuple) return value_annotation(items, bindings, depth + 1);
    for (size_t i = 0; i < items->u.List.elts.count; ++i) {
        if (!value_annotation(items->u.List.elts.items[i], bindings, depth + 1)) return false;
    }
    return true;
}

static bool callable_import(const PyNode *node, const PyNode *binding) {
    if (!binding || node->kind != PY_ImportFrom || node->u.ImportFrom.level || !node->u.ImportFrom.module) {
        return false;
    }
    const char *module = node->u.ImportFrom.module;
    if (!md_equal(module, "typing") && !md_equal(module, "collections.abc")) return false;
    PyList names = node->u.ImportFrom.names;
    for (size_t i = 0; i < names.count; ++i) {
        const PyNode *alias = names.items[i];
        if (alias == binding && !alias->u.alias.asname && md_equal(alias->u.alias.name, "Callable")) return true;
    }
    return false;
}

static bool callable_annotation(const PyNode *node, const MdMap *bindings) {
    if (!node || node->kind != PY_Subscript || !name_is(node->u.Subscript.value, "Callable") ||
        !md_map_get(bindings, "Callable") || md_map_has(bindings, "*")) return false;
    const PyNode *signature = node->u.Subscript.slice;
    if (signature->kind != PY_Tuple || signature->u.List.elts.count != 2) return false;
    const PyNode *parameters = signature->u.List.elts.items[0];
    const PyNode *result = signature->u.List.elts.items[1];
    if (parameters->kind != PY_List || parameters->u.List.elts.count != 1 ||
        !name_is(result, "str") || !scalar_annotation(result, bindings)) return false;
    const PyNode *parameter = parameters->u.List.elts.items[0];
    return (name_is(parameter, "int") || name_is(parameter, "float")) && scalar_annotation(parameter, bindings);
}

static bool supported_annotation(const PyNode *node, const MdMap *bindings, bool has_callable_import) {
    return value_annotation(node, bindings, 0) || (has_callable_import && callable_annotation(node, bindings));
}

/* Map module-level bindings. Retained statements must not be mistaken for built-ins or a different definition. */
static void bind_name(MdMap *bindings, const char *name, PyNode *node) {
    md_map_set(bindings, name, md_map_has(bindings, name) ? NULL : node);
}

static void collect_bindings(MdArena *arena, PyList body, MdMap *bindings) {
    for (size_t i = 0; i < body.count; ++i) {
        PyNodeVec nodes = {0};
        md_vec_push(&nodes, body.items[i]);
        for (size_t j = 0; j < nodes.count; ++j) {
            PyNode *node = nodes.items[j];
            switch (node->kind) {
            case PY_FunctionDef: case PY_AsyncFunctionDef:
                bind_name(bindings, node->u.FunctionDef.name, node);
                break;
            case PY_ClassDef:
                bind_name(bindings, node->u.ClassDef.name, node);
                break;
            case PY_alias: {
                const char *name = node->u.alias.asname;
                if (!name) name = md_strndup(arena, node->u.alias.name, strcspn(node->u.alias.name, "."));
                bind_name(bindings, name, node);
                break;
            }
            case PY_Name:
                if (node->u.Name.ctx != PY_Load) bind_name(bindings, node->u.Name.id, node);
                break;
            default:
                py_children(node, &nodes);
                break;
            }
        }
        md_vec_free(&nodes);
    }
}

typedef struct {
    const char *message;
    int line;
} Limitation;

static Limitation limitation(const PyNode *node, const char *message) {
    return (Limitation){message, node->lineno};
}


/* The native backends carry a text message. Keep the Python class in the
 * prefix so a handler can select it and rethrow an unmatched exception. */
static const struct { const char *name, *parent; } error_types[] = {
    {"Exception", NULL},
    {"ValueError", "Exception"},
    {"TypeError", "Exception"},
    {"LookupError", "Exception"},
    {"IndexError", "LookupError"},
    {"ArithmeticError", "Exception"},
    {"ZeroDivisionError", "ArithmeticError"},
    {"OverflowError", "ArithmeticError"},
    {"OSError", "Exception"},
    {"FileNotFoundError", "OSError"},
};

typedef struct {
    MdArena *arena;
    const MdMap *bindings;
    MdMap locals;
    const PyNode *returns;
    const PyNode *root;
    const char *caught;
    size_t serial;
    Limitation issue;
} PythonErrors;

static void error_locals(PythonErrors *errors, const PyNode *root) {
    PyNodeVec nodes = {0};
    errors->root = root;
    py_walk(root, &nodes);
    for (size_t i = 0; i < nodes.count; ++i) {
        const PyNode *node = nodes.items[i];
        if (node->kind == PY_arg) md_map_set(&errors->locals, node->u.arg.arg, NULL);
        else if (node->kind == PY_Name && node->u.Name.ctx != PY_Load)
            md_map_set(&errors->locals, node->u.Name.id, NULL);
        else if (node->kind == PY_ExceptHandler && node->u.ExceptHandler.name)
            md_map_set(&errors->locals, node->u.ExceptHandler.name, NULL);
    }
    md_vec_free(&nodes);
}

static const char *error_class(const PythonErrors *errors, const PyNode *node) {
    if (!node || node->kind != PY_Name || md_map_has(errors->bindings, "*")) return NULL;
    const char *name = node->u.Name.id;
    if (md_map_has(errors->bindings, name) || md_map_has(&errors->locals, name)) return NULL;
    for (size_t i = 0; i < sizeof error_types / sizeof *error_types; ++i) {
        if (md_equal(name, error_types[i].name)) return error_types[i].name;
    }
    return NULL;
}

static bool supported_handler(const PythonErrors *errors, const PyNode *type) {
    if (type && type->kind == PY_Tuple && type->u.List.elts.count) {
        for (size_t i = 0; i < type->u.List.elts.count; ++i) {
            if (!error_class(errors, type->u.List.elts.items[i])) return false;
        }
        return true;
    }
    return error_class(errors, type) != NULL;
}

static bool matches_error(const char *actual, const PyNode *handler) {
    if (handler->kind == PY_Tuple) {
        for (size_t i = 0; i < handler->u.List.elts.count; ++i) {
            if (matches_error(actual, handler->u.List.elts.items[i])) return true;
        }
        return false;
    }
    if (md_equal(actual, handler->u.Name.id)) return true;
    for (size_t i = 0; i < sizeof error_types / sizeof *error_types; ++i) {
        if (md_equal(actual, error_types[i].name) && error_types[i].parent)
            return matches_error(error_types[i].parent, handler);
    }
    return false;
}

static const char *raised_class(const PythonErrors *errors, const PyNode *node) {
    const PyNode *exc = node->u.Raise.exc;
    if (node->u.Raise.cause || !exc || exc->kind != PY_Call || exc->u.Call.args.count > 1 ||
        exc->u.Call.keywords.count) return NULL;
    return error_class(errors, exc->u.Call.func);
}

/* Accept a caught object when its only use is str(error). In that case
 * a scoped string preserves what the surrounding Python code can observe. */
static bool text_error_binding(PythonErrors *errors, const PyNode *handler) {
    const char *name = handler->u.ExceptHandler.name;
    if (!name) return true;
    if (md_map_has(errors->bindings, "str") || md_map_has(&errors->locals, "str") ||
        md_map_has(errors->bindings, name)) return false;
    size_t uses = 0;
    for (size_t i = 0; i < handler->u.ExceptHandler.body.count; ++i) {
        PyNodeVec nodes = {0};
        py_walk(handler->u.ExceptHandler.body.items[i], &nodes);
        for (size_t j = 0; j < nodes.count; ++j) {
            const PyNode *call = nodes.items[j];
            if (call->kind == PY_Call && name_is(call->u.Call.func, "str") &&
                call->u.Call.args.count == 1 && !call->u.Call.keywords.count &&
                name_is(call->u.Call.args.items[0], name)) ++uses;
        }
        md_vec_free(&nodes);
    }
    PyNodeVec nodes = {0};
    py_walk(errors->root, &nodes);
    size_t mentions = 0, declarations = 0;
    for (size_t i = 0; i < nodes.count; ++i) {
        const PyNode *node = nodes.items[i];
        if (name_is(node, name)) ++mentions;
        else if ((node->kind == PY_ExceptHandler && node->u.ExceptHandler.name &&
                  md_equal(node->u.ExceptHandler.name, name)) ||
                 (node->kind == PY_arg && md_equal(node->u.arg.arg, name))) ++declarations;
    }
    md_vec_free(&nodes);
    return mentions == uses && declarations == 1;
}

static Limitation scan_code(MdArena *arena, const PyNode *root, const MdMap *bindings,
                            const MdMap *callable_parameters, PythonErrors *errors, bool *host_only, bool *full) {
    Limitation issue = {0};
    PyNodeVec nodes = {0};
    py_walk(root, &nodes);
    for (size_t i = 0; !issue.message && i < nodes.count; ++i) {
        const PyNode *node = nodes.items[i];
        switch (node->kind) {
        case PY_If: case PY_While: case PY_For: case PY_Return: case PY_Pass: case PY_Break: case PY_Continue:
        case PY_UnaryOp: case PY_BinOp: case PY_BoolOp: case PY_Compare:
        case PY_AugAssign: case PY_AnnAssign: case PY_Assign: case PY_Name: case PY_Expr:
            break;
        case PY_Constant:
            if (host_only && (node->u.Constant.kind == PY_C_STR || node->u.Constant.kind == PY_C_NONE)) {
                *host_only = true;
            }
            break;
        case PY_Tuple: case PY_Subscript: case PY_JoinedStr:
            if (host_only) *host_only = true;
            break;
        case PY_Raise:
            if ((node->u.Raise.exc || node->u.Raise.cause) && !raised_class(errors, node))
                issue = limitation(node, "raise needs a supported built-in exception with at most one text argument");
            *full = true;
            break;
        case PY_Try:
            if (node->u.Try.finalbody.count) issue = limitation(node, "try with finally is unsupported");
            *full = true;
            break;
        case PY_ExceptHandler:
            if (!supported_handler(errors, node->u.ExceptHandler.type))
                issue = limitation(node, "except needs a supported built-in exception type");
            else if (!text_error_binding(errors, node))
                issue = limitation(node, "a caught exception can only be used as str(error) inside its handler");
            break;
        case PY_keyword:
            if (!node->u.keyword.arg) issue = limitation(node, "keyword argument unpacking is outside the scalar subset");
            break;
        case PY_FormattedValue:
            if (node->u.FormattedValue.format_spec || node->u.FormattedValue.conversion != -1) {
                issue = limitation(node, "f-string conversions and format specs are outside the scalar subset");
            }
            break;
        case PY_Call: {
            const PyNode *callee = node->u.Call.func;
            if (callee->kind != PY_Name) {
                issue = limitation(node, "only simple positional calls are supported for an unresolved callee");
                break;
            }
            const char *name = callee->u.Name.id;
            if (host_only && (md_equal(name, "str") || md_equal(name, "print"))) *host_only = true;
            bool callable = callable_parameters && md_map_has(callable_parameters, name);
            if (node->u.Call.keywords.count && (builtin(name) || callable)) {
                issue = limitation(node, "keyword arguments need a named function with a checked signature");
                break;
            }
            if (callable || error_class(errors, callee)) break;
            const PyNode *binding = md_map_get(bindings, name);
            if (md_equal(name, "parallel_range") || md_equal(name, "utf8_byte") || md_equal(name, "utf8_char") ||
                md_equal(name, "fail") ||
                (builtin(name) && md_map_has(bindings, name)) ||
                md_map_has(bindings, "*") ||
                (!builtin(name) && (!binding || binding->kind != PY_FunctionDef))) {
                issue = limitation(node, md_format(arena, "call to '%s' depends on a retained binding", name));
            }
            break;
        }
        default:
            issue = limitation(node, md_format(arena, "Python %s is outside the scalar subset", py_kind_name(node->kind)));
            break;
        }
        if (node->kind == PY_Name && node->u.Name.ctx != PY_Load && builtin(node->u.Name.id)) {
            issue = limitation(node, "the code rebinds a compiler built-in");
        }
    }
    md_vec_free(&nodes);
    return issue;
}

static PyNode *error_node(PythonErrors *errors, PyNode value) {
    PyNode *node = md_alloc(errors->arena, sizeof *node);
    *node = value;
    return node;
}

static PyList finish_nodes(PythonErrors *errors, PyNodeVec *nodes) {
    PyList list = {0};
    if (nodes->count) {
        list.items = md_alloc(errors->arena, nodes->count * sizeof(*list.items));
        list.count = nodes->count;
        memcpy(list.items, nodes->items, list.count * sizeof(*list.items));
    }
    md_vec_free(nodes);
    return list;
}

static PyList one_node(PythonErrors *errors, PyNode *node) {
    PyNode **items = md_alloc(errors->arena, sizeof(*items));
    *items = node;
    return (PyList){items, 1};
}

static const char *error_temp(PythonErrors *errors) {
    const char *name;
    do {
        name = md_format(errors->arena, "_mdcode_exception_%zu", errors->serial++);
    } while (md_map_has(errors->bindings, name) || md_map_has(&errors->locals, name));
    return name;
}

static PyNode *error_name(PythonErrors *errors, const char *name, PyCtx ctx) {
    return error_node(errors, (PyNode){.kind = PY_Name, .u.Name = {name, ctx}});
}

static PyNode *error_text(PythonErrors *errors, const char *text) {
    return error_node(errors, (PyNode){.kind = PY_Constant,
        .u.Constant = {.kind = PY_C_STR, .text = text, .size = strlen(text)}});
}

static PyNode *error_raise(PythonErrors *errors, PyNode *message) {
    PyNode *call = error_node(errors, (PyNode){.kind = PY_Call,
        .u.Call = {.func = error_name(errors, "Error", PY_Load), .args = one_node(errors, message)}});
    return error_node(errors, (PyNode){.kind = PY_Raise, .u.Raise.exc = call});
}

static PyNode *error_message(PythonErrors *errors, const char *name) {
    return error_node(errors, (PyNode){.kind = PY_Attribute,
        .u.Attribute = {error_name(errors, name, PY_Load), "message", PY_Load}});
}

static PyNode *error_test(PythonErrors *errors, const char *name, const PyNode *handler) {
    PyNodeVec tests = {0};
    for (size_t i = 0; i < sizeof error_types / sizeof *error_types; ++i) {
        const char *type = error_types[i].name;
        if (!matches_error(type, handler)) continue;
        PyNode *method = error_node(errors, (PyNode){.kind = PY_Attribute,
            .u.Attribute = {error_message(errors, name), "startswith", PY_Load}});
        PyNode *prefix = error_text(errors, md_format(errors->arena, "%s: ", type));
        PyNode *call = error_node(errors, (PyNode){.kind = PY_Call,
            .u.Call = {.func = method, .args = one_node(errors, prefix)}});
        md_vec_push(&tests, call);
    }
    PyList list = finish_nodes(errors, &tests);
    return list.count == 1 ? list.items[0] : error_node(errors, (PyNode){.kind = PY_BoolOp, .u.BoolOp = {PY_Or, list}});
}

static PyNode *result_initial_value(PythonErrors *errors, const PyNode *ret) {
    PyConst value = {0};
    if (name_is(ret, "str")) return error_text(errors, "");
    if (name_is(ret, "int")) value = (PyConst){.kind = PY_C_INT, .digits = "0"};
    else if (name_is(ret, "float")) value.kind = PY_C_FLOAT;
    else if (name_is(ret, "bool")) value.kind = PY_C_FALSE;
    else return NULL;
    return error_node(errors, (PyNode){.kind = PY_Constant, .u.Constant = value});
}

static PyNode *error_bool(PythonErrors *errors, bool value) {
    return error_node(errors, (PyNode){.kind = PY_Constant, .u.Constant = {.kind = value ? PY_C_TRUE : PY_C_FALSE}});
}

static PyNode *error_assign(PythonErrors *errors, const char *name, PyNode *value) {
    PyNode *target = error_name(errors, name, PY_Store);
    return error_node(errors, (PyNode){.kind = PY_Assign, .u.Assign = {one_node(errors, target), value}});
}

static PyNode *error_as_text(PythonErrors *errors, const char *name) {
    PyNode *find = error_node(errors, (PyNode){.kind = PY_Attribute,
        .u.Attribute = {error_message(errors, name), "find", PY_Load}});
    PyNode *colon = error_node(errors, (PyNode){.kind = PY_Call,
        .u.Call = {.func = find, .args = one_node(errors, error_text(errors, ": "))}});
    PyNode *width = error_node(errors, (PyNode){.kind = PY_Constant,
        .u.Constant = {.kind = PY_C_INT, .integer = 2, .digits = "2"}});
    PyNode *start = error_node(errors, (PyNode){.kind = PY_BinOp, .u.BinOp = {colon, PY_Add, width}});
    PyNode *slice = error_node(errors, (PyNode){.kind = PY_Slice, .u.Slice.lower = start});
    return error_node(errors, (PyNode){.kind = PY_Subscript,
        .u.Subscript = {error_message(errors, name), slice, PY_Load}});
}

static bool exits_suite(PyList body) {
    if (!body.count) return false;
    const PyNode *tail = body.items[body.count - 1];
    if (tail->kind == PY_Return || tail->kind == PY_Raise) return true;
    return tail->kind == PY_If && exits_suite(tail->u.If.body) && exits_suite(tail->u.If.orelse);
}

static PyList lower_error_suite(PythonErrors *errors, PyList body);

static void lower_try(PythonErrors *errors, const PyNode *node, PyNodeVec *out) {
    PyList body = node->u.Try.body;
    PyList handlers = node->u.Try.handlers;
    const char *caught = error_temp(errors);
    PyList alternate = one_node(errors, error_raise(errors, error_message(errors, caught)));
    bool handlers_exit = true;
    for (size_t i = handlers.count; i > 0; --i) {
        const PyNode *handler = handlers.items[i - 1];
        PyList suite = handler->u.ExceptHandler.body;
        handlers_exit &= exits_suite(suite);
        const char *previous = errors->caught;
        errors->caught = caught;
        PyList handled = lower_error_suite(errors, suite);
        errors->caught = previous;
        if (errors->issue.message) return;
        if (handler->u.ExceptHandler.name) {
            PyNode **items = md_alloc(errors->arena, (handled.count + 1) * sizeof(*items));
            items[0] = error_assign(errors, handler->u.ExceptHandler.name, error_as_text(errors, caught));
            memcpy(items + 1, handled.items, handled.count * sizeof(*items));
            handled = (PyList){items, handled.count + 1};
        }
        PyNode *branch = error_node(errors, (PyNode){.kind = PY_If,
            .u.If = {error_test(errors, caught, handler->u.ExceptHandler.type), handled, alternate}});
        alternate = one_node(errors, branch);
    }
    PyNode *handler = error_node(errors, (PyNode){.kind = PY_ExceptHandler,
        .u.ExceptHandler = {error_name(errors, "Error", PY_Load), caught, alternate}});

    /* A direct tail return can evaluate inside the protected region and
     * return after the backend has removed the handler. */
    const PyNode *tail = body.items[body.count - 1];
    const char *result = NULL, *completed = NULL;
    PyNodeVec protected = {0};
    if (tail->kind == PY_Return) {
        PyNode *initial = result_initial_value(errors, errors->returns);
        if (!initial || !tail->u.Return.value) {
            errors->issue = limitation(tail, "return inside try needs a scalar result expression");
            return;
        }
        result = error_temp(errors);
        PyNode *declaration = error_node(errors, (PyNode){.kind = PY_AnnAssign,
            .u.AnnAssign = {error_name(errors, result, PY_Store), (PyNode *)errors->returns, initial, true}});
        md_vec_push(out, declaration);
        --body.count;
    }
    if ((result && !handlers_exit) || (!result && node->u.Try.orelse.count)) {
        completed = error_temp(errors);
        md_vec_push(out, error_assign(errors, completed, error_bool(errors, false)));
    }
    PyList rewritten = lower_error_suite(errors, body);
    for (size_t i = 0; i < rewritten.count; ++i) md_vec_push(&protected, rewritten.items[i]);
    if (result) md_vec_push(&protected, error_assign(errors, result, tail->u.Return.value));
    if (completed) md_vec_push(&protected, error_assign(errors, completed, error_bool(errors, true)));
    PyNode *attempt = error_node(errors, (PyNode){.kind = PY_Try,
        .u.Try = {finish_nodes(errors, &protected), one_node(errors, handler), {0}, {0}}});
    md_vec_push(out, attempt);
    if (result) {
        PyNode *last = error_node(errors, (PyNode){.kind = PY_Return, .u.Return.value = error_name(errors, result, PY_Load)});
        if (completed) last = error_node(errors, (PyNode){.kind = PY_If,
            .u.If = {error_name(errors, completed, PY_Load), one_node(errors, last), {0}}});
        md_vec_push(out, last);
    } else if (node->u.Try.orelse.count) {
        PyList otherwise = lower_error_suite(errors, node->u.Try.orelse);
        md_vec_push(out, error_node(errors, (PyNode){.kind = PY_If,
            .u.If = {error_name(errors, completed, PY_Load), otherwise, {0}}}));
    }
}

static PyList lower_error_suite(PythonErrors *errors, PyList body) {
    PyNodeVec lowered = {0};
    for (size_t i = 0; !errors->issue.message && i < body.count; ++i) {
        PyNode *node = body.items[i];
        PyNode copy = *node;
        switch (node->kind) {
        case PY_Raise: {
            if (!node->u.Raise.exc) {
                if (!errors->caught) {
                    errors->issue = limitation(node, "bare raise needs a lexical exception handler");
                    break;
                }
                md_vec_push(&lowered, error_raise(errors, error_message(errors, errors->caught)));
                continue;
            }
            const char *type = raised_class(errors, node);
            PyList args = node->u.Raise.exc->u.Call.args;
            PyNode *message = error_text(errors, md_format(errors->arena, "%s: ", type));
            if (args.count)
                message = error_node(errors, (PyNode){.kind = PY_BinOp, .u.BinOp = {message, PY_Add, args.items[0]}});
            md_vec_push(&lowered, error_raise(errors, message));
            continue;
        }
        case PY_Try:
            lower_try(errors, node, &lowered);
            continue;
        case PY_If:
            copy.u.If.body = lower_error_suite(errors, copy.u.If.body);
            copy.u.If.orelse = lower_error_suite(errors, copy.u.If.orelse);
            break;
        case PY_While:
            copy.u.While.body = lower_error_suite(errors, copy.u.While.body);
            copy.u.While.orelse = lower_error_suite(errors, copy.u.While.orelse);
            break;
        case PY_For:
            copy.u.For.body = lower_error_suite(errors, copy.u.For.body);
            copy.u.For.orelse = lower_error_suite(errors, copy.u.For.orelse);
            break;
        default:
            md_vec_push(&lowered, node);
            continue;
        }
        md_vec_push(&lowered, error_node(errors, copy));
    }
    return finish_nodes(errors, &lowered);
}


typedef struct {
    const PyNode *node;
    const char *code;
    const char *adapter, *state;
    bool source_messages, numeric, host_only, full;
    MdPythonNumberStyle formatting;
    Limitation issue;
    size_t first_line;
} Routine;

const char *md_python_from_symbol(const ModuleSource *source, const char *local) {
    const PyNode *binding = md_map_get(&source->bindings, local);
    if (!binding || binding->kind != PY_alias) return NULL;

    for (size_t i = 0; i < source->body.count; ++i) {
        const PyNode *import = source->body.items[i];
        if (import->kind != PY_ImportFrom) continue;
        PyList names = import->u.ImportFrom.names;
        for (size_t j = 0; j < names.count; ++j) {
            if (names.items[j] != binding) continue;
            MdBuf qualified = {0};
            for (int level = 0; level < import->u.ImportFrom.level; ++level) md_buf_putc(&qualified, '.');
            if (import->u.ImportFrom.module) md_buf_printf(&qualified, "%s.", import->u.ImportFrom.module);
            md_buf_put(&qualified, binding->u.alias.name);
            const char *symbol = md_buf_take(&qualified, source->arena);
            md_buf_free(&qualified);
            return symbol;
        }
    }
    return NULL;
}

static const PyNode *source_message(const void *context, const PyNode *call, const MdImportCatalog *catalog) {
    const ModuleSource *source = context;
    const PyNode *callee = call->u.Call.func;
    if (!source->messages->count || callee->kind != PY_Name || call->u.Call.keywords.count) return NULL;
    const char *symbol = md_python_from_symbol(source, callee->u.Name.id);
    if (!symbol) return NULL;
    size_t width = strlen(symbol);
    for (size_t k = 0; k < source->messages->count; ++k) {
        const char *option = source->messages->items[k];
        if (!md_starts_with(option, symbol) || option[width] != '=') continue;
        size_t position = (size_t)(option[width + 1] - '0');
        if (position != call->u.Call.args.count) return NULL;
        for (size_t a = 0; a < position; ++a) {
            if (!string_literal(call->u.Call.args.items[a])) return NULL;
        }
        const PyNode *message = call->u.Call.args.items[position - 1];
        return catalog ? md_catalog_message(source->arena, catalog,
                            position == 2 ? call->u.Call.args.items[0] : NULL, message) : message;
    }
    return NULL;
}

/* Find a single unconditional module assignment. The binding index rules out reassignments. */
static const PyNode *initializer(const ModuleSource *source, const PyNode *name, const PyNode **target) {
    if (name->kind != PY_Name) return NULL;
    const char *id = name->u.Name.id;
    const PyNode *binding = md_map_get(&source->bindings, id);
    for (size_t i = 0; binding && i < source->body.count; ++i) {
        const PyNode *node = source->body.items[i];
        if (node->kind == PY_Assign && node->u.Assign.targets.count == 1 &&
            node->u.Assign.targets.items[0] == binding) {
            *target = binding;
            return node->u.Assign.value;
        }
        if (node->kind == PY_AnnAssign && node->u.AnnAssign.target == binding) {
            *target = binding;
            return node->u.AnnAssign.value;
        }
    }
    return NULL;
}

static bool threading_import(const ModuleSource *source, const PyNode *name, bool constructor) {
    if (name->kind != PY_Name) return false;
    const PyNode *binding = md_map_get(&source->bindings, name->u.Name.id);
    if (!binding || binding->kind != PY_alias ||
        !md_equal(binding->u.alias.name, constructor ? "local" : "threading")) return false;
    for (size_t i = 0; i < source->body.count; ++i) {
        const PyNode *node = source->body.items[i];
        PyList aliases;
        if (constructor) {
            if (node->kind != PY_ImportFrom || node->u.ImportFrom.level ||
                !node->u.ImportFrom.module || !md_equal(node->u.ImportFrom.module, "threading")) continue;
            aliases = node->u.ImportFrom.names;
        } else {
            if (node->kind != PY_Import) continue;
            aliases = node->u.Import.names;
        }
        for (size_t j = 0; j < aliases.count; ++j) {
            if (aliases.items[j] == binding) return true;
        }
    }
    return false;
}

static bool thread_local_key(const ModuleSource *source, const PyNode *key) {
    if (key->kind != PY_Attribute) return false;
    const PyNode *target = NULL;
    const PyNode *value = initializer(source, key->u.Attribute.value, &target);
    if (!value || value->kind != PY_Call || value->u.Call.args.count || value->u.Call.keywords.count) return false;
    const PyNode *callee = value->u.Call.func;
    return threading_import(source, callee, true) ||
           (attribute_is(callee, "local") && threading_import(source, callee->u.Attribute.value, false));
}

static bool table_is_read_only(const ModuleSource *source, const PyNode *binding) {
    const char *name = binding->u.Name.id;
    size_t references = 0, reads = 0;
    for (size_t i = 0; i < source->nodes.count; ++i) {
        const PyNode *node = source->nodes.items[i];
        if (node != binding && name_is(node, name)) ++references;
        if (node->kind == PY_Subscript && node->u.Subscript.ctx == PY_Load &&
            name_is(node->u.Subscript.value, name)) ++reads;
        if (node->kind == PY_Call && attribute_is(node->u.Call.func, "get") &&
            name_is(node->u.Call.func->u.Attribute.value, name)) ++reads;
    }
    return references == reads;
}

const PyNode *md_python_readonly_table(const ModuleSource *source, const char *name) {
    const PyNode *binding = NULL, *value = initializer(source,
        &(PyNode){.kind = PY_Name, .u.Name.id = name}, &binding);
    return value && table_is_read_only(source, binding) ? value : NULL;
}

typedef struct {
    const PyNode *table, *key, *fallback;
    bool missing_attribute;
} Lookup;

static const PyNode *statement_value(const PyNode *statement, const char **variable) {
    if (statement->kind == PY_Return) return statement->u.Return.value;
    if (statement->kind == PY_Assign && statement->u.Assign.targets.count == 1) {
        const PyNode *target = statement->u.Assign.targets.items[0];
        if (target->kind == PY_Name) {
            *variable = target->u.Name.id;
            return statement->u.Assign.value;
        }
    }
    return NULL;
}

static Lookup find_lookup(PyList body, const MdMap *bindings) {
    if (body.count == 1 && body.items[0]->kind == PY_Return) {
        const PyNode *call = body.items[0]->u.Return.value;
        if (call && call->kind == PY_Call && call->u.Call.args.count == 2 && !call->u.Call.keywords.count &&
            attribute_is(call->u.Call.func, "get")) {
            return (Lookup){call->u.Call.func->u.Attribute.value,
                            call->u.Call.args.items[0], call->u.Call.args.items[1], false};
        }
    }
    if (body.count < 1 || body.count > 2 || body.items[0]->kind != PY_Try) return (Lookup){0};
    const PyNode *attempt = body.items[0];
    if (attempt->u.Try.body.count != 1 || attempt->u.Try.handlers.count != 1 ||
        attempt->u.Try.orelse.count || attempt->u.Try.finalbody.count) return (Lookup){0};
    const PyNode *handler = attempt->u.Try.handlers.items[0];
    if (handler->u.ExceptHandler.body.count != 1 || handler->u.ExceptHandler.name ||
        md_map_has(bindings, "KeyError")) return (Lookup){0};
    const PyNode *type = handler->u.ExceptHandler.type;
    bool catches_attribute = type && type->kind == PY_Tuple && type->u.List.elts.count == 2 &&
                            !md_map_has(bindings, "AttributeError");
    if (catches_attribute) {
        PyNode **items = type->u.List.elts.items;
        catches_attribute = (name_is(items[0], "KeyError") && name_is(items[1], "AttributeError")) ||
                            (name_is(items[1], "KeyError") && name_is(items[0], "AttributeError"));
    }
    if (!catches_attribute && !name_is(type, "KeyError")) return (Lookup){0};

    const char *value_var = NULL, *fallback_var = NULL;
    const PyNode *value = statement_value(attempt->u.Try.body.items[0], &value_var);
    const PyNode *fallback = statement_value(handler->u.ExceptHandler.body.items[0], &fallback_var);
    if (!value || value->kind != PY_Subscript || !fallback) return (Lookup){0};
    if (body.count == 1) {
        if (value_var || fallback_var) return (Lookup){0};
    } else {
        if (!value_var || !fallback_var || !md_equal(value_var, fallback_var) ||
            body.items[1]->kind != PY_Return || !name_is(body.items[1]->u.Return.value, value_var)) return (Lookup){0};
    }
    return (Lookup){value->u.Subscript.value, value->u.Subscript.slice, fallback, catches_attribute};
}

static bool emit_lookup(MdBuf *code, const char *name, const char *key, const PyNode *table,
                        const PyNode *fallback, bool separator) {
    md_buf_printf(code, "def %s(%s: str) -> str:\n", name, key);
    /* Python keeps the last value for duplicate dictionary keys. */
    for (size_t i = table->u.Dict.keys.count; i > 0; --i) {
        const PyNode *entry = table->u.Dict.keys.items[i - 1], *value = table->u.Dict.values.items[i - 1];
        if (!string_literal(entry) || !string_literal(value) ||
            memchr(entry->u.Constant.text, 0, entry->u.Constant.size) ||
            memchr(value->u.Constant.text, 0, value->u.Constant.size) ||
            (separator && value->u.Constant.size != 1)) return false;
        md_buf_printf(code, "    if %s == ", key);
        md_python_put_text(code, entry);
        md_buf_put(code, ":\n        return ");
        md_python_put_text(code, value);
        md_buf_putc(code, '\n');
    }
    md_buf_put(code, "    return ");
    md_python_put_text(code, fallback);
    return true;
}

/* Compile a literal mapping to scalar comparisons. A thread-local lookup gets a new signature
 * so existing Python calls cannot accidentally resolve to a different API in the imported spec. */
static void lower_lookup(const ModuleSource *source, const PyNode *function, Routine *routine) {
    MdArena *arena = source->arena;
    const MdMap *bindings = &source->bindings;
    if (!name_is(function->u.FunctionDef.returns, "str") || md_map_has(bindings, "*")) return;
    Lookup lookup = find_lookup(function->u.FunctionDef.body, bindings);
    if (!lookup.table || !string_literal(lookup.fallback) ||
        memchr(lookup.fallback->u.Constant.text, 0, lookup.fallback->u.Constant.size)) return;
    const PyNode *binding = NULL;
    const PyNode *table = initializer(source, lookup.table, &binding);
    if (!table || table->kind != PY_Dict) return;
    if (!table_is_read_only(source, binding)) {
        routine->issue = limitation(lookup.table, "lookup table has a write or an escaping reference");
        return;
    }

    PyList args = function->u.FunctionDef.args->u.arguments.args;
    const char *name = function->u.FunctionDef.name, *key = "key";
    bool explicit_state = false;
    if (args.count == 1 && name_is(args.items[0]->u.arg.annotation, "str") &&
        name_is(lookup.key, args.items[0]->u.arg.arg)) {
        key = args.items[0]->u.arg.arg;
        if (name_is(lookup.table, key) || md_equal(key, "KeyError") || md_equal(key, "AttributeError")) return;
    } else if (!args.count && lookup.missing_attribute && thread_local_key(source, lookup.key)) {
        name = md_format(arena, "%s_for_key", name);
        if (md_map_has(bindings, name)) return;
        explicit_state = true;
    } else {
        return;
    }

    const char *state = explicit_state ? py_unparse(arena, lookup.key) : NULL;
    MdBuf code = {0};
    if (state) md_buf_printf(&code, "# Pass %s as the lookup key. An unmatched key selects the fallback.\n", state);
    if (!emit_lookup(&code, name, key, table, lookup.fallback, false)) {
        routine->issue = limitation(table, "lookup table needs literal string keys and values");
        md_buf_free(&code);
        return;
    }
    routine->code = md_buf_take(&code, arena);
    md_buf_free(&code);
    if (state) {
        routine->adapter = md_format(arena, "%s(key: str)", name);
        routine->state = state;
    }
}

const char *md_python_separator_code(const ModuleSource *source, const char *prefix, bool require_imports) {
    static const char *const names[] = {"thousands_separator", "decimal_separator"};
    for (size_t i = 0; require_imports && i < sizeof names / sizeof *names; ++i) {
        const char *qualified = md_python_from_symbol(source, names[i]);
        if (!qualified || !md_equal(qualified, md_format(source->arena, ".i18n.%s", names[i]))) return NULL;
    }
    const char *file = basename_of(source->path);
    const char *path = md_format(source->arena, "%.*si18n.py", (int)(file - source->path), source->path);
    if (md_host_path_kind(path) != MD_PATH_FILE) return NULL;
    MdBuf text = {0}, code = {0};
    if (!read_python(path, &text)) {
        md_buf_free(&text);
        return NULL;
    }
    PySyntaxError error = {0};
    const PyNode *tree = parse_python(source->arena, &text, &error);
    md_buf_free(&text);
    if (!tree) return NULL;
    ModuleSource sibling = {.arena = source->arena, .body = tree->u.Module.body};
    collect_bindings(sibling.arena, sibling.body, &sibling.bindings);
    py_walk(tree, &sibling.nodes);
    bool ok = !md_map_has(&sibling.bindings, "*");
    const PyNode *shared_key = NULL;
    for (size_t i = 0; ok && i < sizeof names / sizeof *names; ++i) {
        const PyNode *get = md_map_get(&sibling.bindings, names[i]);
        if (!get || get->kind != PY_FunctionDef || get->u.FunctionDef.decorator_list.count ||
            get->u.FunctionDef.args->u.arguments.args.count || get->u.FunctionDef.args->u.arguments.posonlyargs.count ||
            get->u.FunctionDef.args->u.arguments.kwonlyargs.count || get->u.FunctionDef.args->u.arguments.vararg ||
            get->u.FunctionDef.args->u.arguments.kwarg) {
            ok = false;
            break;
        }
        PyList body = get->u.FunctionDef.body;
        if (body.count && docstring(body.items[0])) { ++body.items; --body.count; }
        Lookup lookup = find_lookup(body, &sibling.bindings);
        const PyNode *binding = NULL;
        const PyNode *table = lookup.table ? initializer(&sibling, lookup.table, &binding) : NULL;
        if (!table || table->kind != PY_Dict || !table_is_read_only(&sibling, binding) ||
            !lookup.missing_attribute || !thread_local_key(&sibling, lookup.key) ||
            (shared_key && !md_equal(py_unparse(source->arena, shared_key), py_unparse(source->arena, lookup.key))) ||
            !string_literal(lookup.fallback) || lookup.fallback->u.Constant.size != 1 ||
            lookup.fallback->u.Constant.text[0] == 0) {
            ok = false;
            break;
        }
        shared_key = lookup.key;
        ok = emit_lookup(&code, md_format(source->arena, "%s_%s", prefix, names[i]), "key", table,
                         lookup.fallback, true);
        md_buf_put(&code, "\n\n");
    }
    md_vec_free(&sibling.nodes);
    md_map_free(&sibling.bindings);
    const char *result = ok ? md_buf_take(&code, source->arena) : NULL;
    md_buf_free(&code);
    return result;
}

static Routine convert_function(const ModuleSource *source, PyNode *node) {
    MdArena *arena = source->arena;
    const MdMap *bindings = &source->bindings;
    Routine routine = {.node = node};
    const char *name = node->u.FunctionDef.name;
    const PyNode *args = node->u.FunctionDef.args;
    PyNode function = *node;
    PyList *body = &function.u.FunctionDef.body;
    if (body->count && docstring(body->items[0])) {
        ++body->items;
        --body->count;
    }
    if (node->kind == PY_AsyncFunctionDef || node->u.FunctionDef.decorator_list.count ||
        node->u.FunctionDef.type_params.count) {
        routine.issue = limitation(node, "async, decorators, and generic parameters are outside the scalar subset");
    } else if (builtin(name) || md_map_get(bindings, name) != node) {
        routine.issue = limitation(node, "the function name is rebound or reserved");
    }
    if (!routine.issue.message) {
        routine.code = md_python_nonfinite_function(source, &function);
        if (routine.code) {
            routine.numeric = true;
            return routine;
        }
        const char *reason = NULL;
        routine.code = md_python_format_adapter(source, &function, &routine.formatting, &reason);
        if (routine.code) {
            if (routine.formatting == MD_PY_LIST) {
                routine.adapter = md_format(arena, "%s_push`, `%s_join", name, name);
            } else if (routine.formatting == MD_PY_LOCALE) {
                routine.adapter = md_equal(name, "activate") ? "activate_key`, `try_activate_key`, `activate_available" : "deactivate_key";
            } else if (routine.formatting == MD_PY_TIME) {
                if (md_equal(name, "naturalday")) routine.adapter = "naturalday_date`, `naturalday_relative`, `naturalday_text";
                else if (md_equal(name, "naturaldate")) routine.adapter = "naturaldate_date`, `naturaldate_text";
                else routine.adapter = md_format(arena, "%s_parts`, `%s_seconds`, `%s_text", name, name, name);
            } else if (routine.formatting == MD_PY_NUMBER_LOCALIZED && md_equal(name, "intcomma")) {
                routine.adapter = "intcomma_int`, `intcomma_float`, `intcomma_text`, `intcomma_optional_int`, "
                                  "`intcomma_optional_float`, `intcomma_optional_text";
            } else if (routine.formatting == MD_PY_NUMBER_SIZE) {
                routine.adapter = md_format(arena, "%s_int`, `%s_float`, `%s_text`, `%s_bigint", name, name, name, name);
            } else if (routine.formatting == MD_PY_NUMBER_FORMAT) {
                routine.adapter = args->u.arguments.args.count == 6
                    ? md_format(arena, "%s_int`, `%s_float`, `%s_fixed`, `%s_callback_int`, `%s_callback_float`, "
                                "`%s_optional_int`, `%s_optional_float", name, name, name, name, name, name, name)
                    : md_format(arena, "%s_int`, `%s_float", name, name);
            } else {
                routine.adapter = md_format(arena, "%s_int`, `%s_float`, `%s_text", name, name, name);
            }
            return routine;
        }
        if (reason) {
            routine.issue = limitation(node, reason);
            return routine;
        }
        MdIntegerAdapter integer = md_python_integer_adapter(arena, &function, bindings, source_message, source,
                                                            source->catalogs);
        if (integer.code) {
            routine.code = integer.code;
            routine.adapter = integer.signature;
            routine.source_messages = integer.source_messages;
            routine.numeric = integer.numeric;
            return routine;
        }
    }
    const PyNode *binding = md_map_get(bindings, "Callable");
    bool has_callable_import = false;
    for (size_t i = 0; binding && !has_callable_import && i < source->body.count; ++i) {
        has_callable_import = callable_import(source->body.items[i], binding);
    }
    if (!routine.issue.message && (args->u.arguments.vararg || args->u.arguments.kwarg)) {
        routine.issue = limitation(node, "variadic parameters are outside the scalar subset");
    } else if (!routine.issue.message && !supported_annotation(node->u.FunctionDef.returns, bindings, has_callable_import)) {
        routine.issue = limitation(node, "return annotation needs a supported scalar, optional, tuple, or callable type");
    }
    const PyNode *result = node->u.FunctionDef.returns;
    routine.host_only = !scalar_annotation(result, bindings) || name_is(result, "str");
    MdMap callable_parameters = {0};
    PyList parameters[] = {args->u.arguments.posonlyargs, args->u.arguments.args, args->u.arguments.kwonlyargs};
    for (size_t group = 0; !routine.issue.message && group < sizeof parameters / sizeof *parameters; ++group) {
        for (size_t i = 0; !routine.issue.message && i < parameters[group].count; ++i) {
            const PyNode *arg = parameters[group].items[i];
            if (builtin(arg->u.arg.arg)) {
                routine.issue = limitation(arg, "parameter needs a name distinct from built-ins");
            } else if (!value_annotation(arg->u.arg.annotation, bindings, 0)) {
                if (has_callable_import && callable_annotation(arg->u.arg.annotation, bindings)) {
                    md_map_set(&callable_parameters, arg->u.arg.arg, (void *)arg);
                    routine.host_only = true;
                } else {
                    routine.issue = limitation(arg, "parameter annotation needs a supported scalar, optional, tuple, or callable type");
                }
            } else if (!scalar_annotation(arg->u.arg.annotation, bindings) || name_is(arg->u.arg.annotation, "str")) {
                routine.host_only = true;
            }
        }
    }
    if (!routine.issue.message) lower_lookup(source, &function, &routine);
    if (!routine.code && !routine.issue.message) {
        PythonErrors errors = {.arena = arena, .bindings = bindings, .returns = function.u.FunctionDef.returns};
        error_locals(&errors, &function);
        for (size_t i = 0; !routine.issue.message && i < body->count; ++i) {
            routine.issue = scan_code(arena, body->items[i], bindings, &callable_parameters, &errors,
                                      &routine.host_only, &routine.full);
        }
        if (!routine.issue.message && routine.full) {
            *body = lower_error_suite(&errors, *body);
            routine.issue = errors.issue;
        }
        md_map_free(&errors.locals);
        if (!routine.issue.message) routine.code = py_unparse(arena, &function);
    }
    md_map_free(&callable_parameters);
    return routine;
}

typedef struct {
    const PyNode *node;
    const char *code;
    size_t first_line;
    bool full;
} MainStatement;

typedef struct {
    MD_VEC(Routine) routines;
    MD_VEC(MainStatement) main;
    const char *time_code;
    bool retained_main;
} Module;

static void add_main(MdArena *arena, Module *module, const PyNode *node, const MdMap *bindings, MdBuf *report) {
    PythonErrors errors = {.arena = arena, .bindings = bindings};
    error_locals(&errors, node);
    bool full = false;
    Limitation issue = scan_code(arena, node, bindings, NULL, &errors, NULL, &full);
    const char *code = NULL;
    if (!issue.message) {
        if (full) {
            PyNode *statement = (PyNode *)node;
            PyList body = lower_error_suite(&errors, (PyList){&statement, 1});
            issue = errors.issue;
            if (!issue.message) code = py_unparse(arena, &(PyNode){.kind = PY_Module, .u.Module.body = body});
        } else {
            code = py_unparse(arena, node);
        }
    }
    md_map_free(&errors.locals);
    if (issue.message) {
        md_buf_printf(report, "- Line %d, retained statement: %s.\n", issue.line, issue.message);
        module->retained_main = true;
    } else {
        md_vec_push(&module->main, ((MainStatement){.node = node, .code = code, .full = full}));
    }
}

static void convert_module(MdArena *arena, const PyNode *tree, const MdSourceMessages *messages,
                           const MdImportCatalogs *catalogs, const char *path, Module *module, MdBuf *report) {
    PyList body = tree->u.Module.body;
    ModuleSource source = {.arena = arena, .path = path, .body = body, .messages = messages, .catalogs = catalogs};
    collect_bindings(arena, body, &source.bindings);
    py_walk(tree, &source.nodes);
    bool main_started = false;
    for (size_t i = 0; i < body.count; ++i) {
        PyNode *node = body.items[i];
        if ((i == 0 && docstring(node)) || future_annotations(node) ||
            (callable_import(node, md_map_get(&source.bindings, "Callable")) &&
             node->u.ImportFrom.names.count == 1)) continue;
        if (node->kind == PY_FunctionDef || node->kind == PY_AsyncFunctionDef) {
            md_vec_push(&module->routines, convert_function(&source, node));
            if (main_started && !module->retained_main) {
                md_buf_printf(report, "- Line %d, retained Main: a definition follows executable statements.\n", node->lineno);
                module->retained_main = true;
            }
            continue;
        }
        main_started = true;
        if (script_guard(node) && !md_map_has(&source.bindings, "__name__")) {
            for (size_t j = 0; j < node->u.If.body.count; ++j) {
                add_main(arena, module, node->u.If.body.items[j], &source.bindings, report);
            }
        } else {
            add_main(arena, module, node, &source.bindings, report);
        }
    }
    for (size_t i = 0; i < module->routines.count; ++i) {
        if (module->routines.items[i].formatting != MD_PY_TIME) continue;
        module->time_code = md_python_time_support(&source);
        break;
    }
    if (!module->time_code) {
        for (size_t i = 0; i < module->routines.count; ++i) {
            Routine *routine = &module->routines.items[i];
            if (routine->formatting == MD_PY_TIME)
                routine->issue = limitation(routine->node, "date and time formatting needs read-only locale separator tables");
        }
    }
    md_vec_free(&source.nodes);
    md_map_free(&source.bindings);
}

static void put_code(MdBuf *spec, const char *code, size_t *line) {
    md_buf_put(spec, code);
    md_buf_putc(spec, '\n');
    for (const char *p = code; *p; ++p) {
        if (*p == '\n') ++*line;
    }
    ++*line;
}

enum {
    HELPERS_NUMERIC = 1, HELPERS_FORMAT = 2, HELPERS_NOTATION = 4, HELPERS_TIME = 8, HELPERS_LIST = 16,
    HOST_ONLY = 32, FULL_BACKEND = 64
};

static unsigned module_helpers(const Module *module) {
    unsigned helpers = 0;
    for (size_t i = 0; i < module->routines.count; ++i) {
        const Routine *routine = &module->routines.items[i];
        if (routine->issue.message) continue;
        if (routine->numeric) helpers |= HELPERS_NUMERIC;
        if (routine->host_only) helpers |= HOST_ONLY;
        if (routine->full) helpers |= FULL_BACKEND;
        if (routine->formatting != MD_PY_NUMBER_NONE && routine->formatting != MD_PY_LIST &&
            routine->formatting != MD_PY_LOCALE) helpers |= HELPERS_NUMERIC | HELPERS_FORMAT;
        if (routine->formatting == MD_PY_NUMBER_FRACTION || routine->formatting == MD_PY_NUMBER_SCIENTIFIC)
            helpers |= HELPERS_NOTATION;
        if (routine->formatting == MD_PY_TIME) helpers |= HELPERS_TIME;
        if (routine->formatting == MD_PY_LIST) helpers |= HELPERS_LIST | HELPERS_NUMERIC;
        if (routine->formatting == MD_PY_LOCALE) helpers |= HELPERS_NUMERIC;
    }
    return helpers;
}

static void put_helpers(MdBuf *spec, unsigned helpers, const char *time_code, size_t *line) {
    if (helpers & HELPERS_NUMERIC) put_code(spec, md_import_numeric_source, line);
    if (helpers & HELPERS_FORMAT) put_code(spec, md_import_format_source, line);
    if (helpers & HELPERS_NOTATION) put_code(spec, md_import_notation_source, line);
    if (helpers & HELPERS_LIST) put_code(spec, md_import_list_source, line);
    if (helpers & HELPERS_TIME) {
        put_code(spec, md_import_time_source, line);
        put_code(spec, time_code, line);
    }
}

static bool full_main(const Module *module) {
    for (size_t i = 0; !module->retained_main && i < module->main.count; ++i) {
        if (module->main.items[i].full) return true;
    }
    return false;
}

static const char *function_heading(unsigned helpers) {
    return helpers ? "## Host Functions\n\n```mdcode\n" : "## Functions\n\n```mdcode\n";
}

static unsigned render_spec(MdBuf *spec, const char *project, Module *module) {
    md_buf_clear(spec);
    md_buf_printf(spec, "---\nproject: %s\n---\n\n# Imported Python\n\n", project);
    if (module->retained_main) {
        md_buf_put(spec, "The original module statements were retained separately. Main is a no-op.\n\n");
    } else if (!module->main.count) {
        md_buf_put(spec, "This module has no converted entry point. Main is a no-op.\n\n");
    }
    size_t line = module->retained_main || !module->main.count ? 9 : 7;
    bool functions = false;
    unsigned helpers = module_helpers(module);
    if (full_main(module)) helpers |= FULL_BACKEND;
    for (size_t i = 0; i < module->routines.count; ++i) {
        Routine *routine = &module->routines.items[i];
        if (routine->issue.message) continue;
        if (!functions) {
            md_buf_put(spec, function_heading(helpers));
            line += 3;
            functions = true;
            put_helpers(spec, helpers, module->time_code, &line);
        }
        routine->first_line = line;
        put_code(spec, routine->code, &line);
    }
    if (functions) {
        md_buf_put(spec, "```\n\n");
        line += 2;
    }
    md_buf_put(spec, "## Main\n\n```mdcode\n");
    line += 3;
    if (!module->retained_main && module->main.count) {
        for (size_t i = 0; i < module->main.count; ++i) {
            module->main.items[i].first_line = line;
            put_code(spec, module->main.items[i].code, &line);
        }
    } else {
        md_buf_put(spec, "pass\n");
    }
    md_buf_put(spec, "```\n");
    return helpers;
}

static bool retain_rejected(Module *module, MdBuf *report, const MdCheckError *error) {
    if (!module->retained_main && module->main.count && error->line >= module->main.items[0].first_line) {
        const MainStatement *owner = &module->main.items[0];
        for (size_t i = 1; i < module->main.count && module->main.items[i].first_line <= error->line; ++i) {
            owner = &module->main.items[i];
        }
        md_buf_printf(report, "- Line %d, retained Main: %s.\n", owner->node->lineno, error->message);
        module->retained_main = true;
        return true;
    }
    for (size_t i = module->routines.count; i > 0; --i) {
        Routine *routine = &module->routines.items[i - 1];
        if (routine->issue.message || error->line < routine->first_line) continue;
        routine->issue = limitation(routine->node, error->message);
        return true;
    }
    return false;
}

static bool validate_full_spec(MdArena *arena, const char *text, MdCheckError *error) {
    MdArena scratch = {0};
    MdError first = {0};
    bool ok = md_check_full_candidate(&scratch, text, &first);
    if (!ok) {
        *error = (MdCheckError){first.line, first.col_start, md_strdup(arena, first.message)};
    }
    md_arena_free(&scratch);
    return ok;
}

static bool validate_spec(MdArena *arena, const char *output, const MdBuf *spec, unsigned helpers, MdCheckError *error) {
    if (helpers & FULL_BACKEND) return validate_full_spec(arena, spec->data, error);
    char *temporary = md_format(arena, "%s/.candidate.XXXXXX", output);
    FILE *candidate = md_host_stage(temporary);
    if (!candidate) return io_error(temporary);
    MdSource source = {0};
    bool written = fwrite(spec->data, 1, spec->length, candidate) == spec->length && fseek(candidate, 0, SEEK_SET) == 0;
    bool ok = written && md_check_candidate(candidate, &source, error);
    md_free_source(&source);
    if (fclose(candidate) != 0 || !written) {
        *error = (MdCheckError){0};
        ok = io_error(temporary);
    }
    md_host_discard(temporary);
    return ok;
}

static bool check_spec(MdArena *arena, const char *output, const char *project,
                       Module *module, MdBuf *spec, MdBuf *report) {
    for (;;) {
        for (size_t i = 0; !module->retained_main && module->main.count && i < module->routines.count; ++i) {
            if (module->routines.items[i].issue.message) {
                md_buf_put(report, "- Main was retained because the source contains untranslated definitions.\n");
                module->retained_main = true;
            }
        }
        unsigned helpers = render_spec(spec, project, module);
        MdCheckError error = {0};
        if (validate_spec(arena, output, spec, helpers, &error)) return true;
        if (!error.message || !retain_rejected(module, report, &error)) {
            fprintf(stderr, "error: could not validate the imported spec for %s: %s\n", project,
                    error.message ? error.message : "unknown compiler error");
            return false;
        }
    }
}

static char *project_name(MdArena *arena, const char *relative) {
    const char *name = basename_of(relative);
    size_t length = strlen(name) - 3;
    char *project = md_alloc(arena, length + sizeof "py_");
    memcpy(project, "py_", 3);
    for (size_t i = 0; i < length; ++i) {
        char ch = md_lower(name[i]);
        project[i + 3] = md_alpha(ch) || md_digit(ch) ? ch : '_';
    }
    return project;
}

typedef struct {
    size_t files, specs, functions, converted, adapted, integer_adapters, numeric_adapters, formatting, notation;
    size_t other_format, sizes, time, lists;
    size_t scripts, partial;
} Coverage;

typedef struct {
    MdBuf functions, time_code, version;
    unsigned helpers;
    bool reexports_version;
} Bundle;

static bool append_bundle(Bundle *bundle, const Module *module, const PyNode *tree, const char *relative) {
    unsigned helpers = module_helpers(module);
    if (helpers & HELPERS_TIME) {
        if (!bundle->time_code.length) md_buf_put(&bundle->time_code, module->time_code);
        else if (!md_equal(bundle->time_code.data, module->time_code)) {
            fputs("error: the bundle contains incompatible date and time support modules\n", stderr);
            return false;
        }
    }
    bundle->helpers |= helpers;
    for (size_t i = 0; i < module->routines.count; ++i) {
        const Routine *routine = &module->routines.items[i];
        if (!routine->issue.message) md_buf_printf(&bundle->functions, "%s\n", routine->code);
    }
    PyList body = tree->u.Module.body;
    for (size_t i = 0; i < body.count; ++i) {
        const PyNode *node = body.items[i];
        if (md_equal(relative, "__init__.py") && node->kind == PY_ImportFrom && node->u.ImportFrom.level == 1 &&
            node->u.ImportFrom.module && md_equal(node->u.ImportFrom.module, "_version")) {
            PyList names = node->u.ImportFrom.names;
            for (size_t j = 0; j < names.count; ++j) {
                const PyNode *alias = names.items[j];
                if (!alias->u.alias.asname && md_equal(alias->u.alias.name, "__version__")) bundle->reexports_version = true;
            }
        }
        if (md_equal(relative, "_version.py") && node->kind == PY_Assign && string_literal(node->u.Assign.value)) {
            for (size_t j = 0; j < node->u.Assign.targets.count; ++j) {
                if (!name_is(node->u.Assign.targets.items[j], "__version__")) continue;
                md_buf_clear(&bundle->version);
                const PyNode *literal = node->u.Assign.value;
                if (!memchr(literal->u.Constant.text, 0, literal->u.Constant.size)) md_python_put_text(&bundle->version, literal);
            }
        }
    }
    return true;
}

static bool write_bundle(MdArena *arena, const char *output, const Bundle *bundle, MdBuf *report) {
    if (!bundle->functions.length) {
        fputs("error: the import has no functions to bundle\n", stderr);
        return false;
    }
    MdBuf spec = {0};
    md_buf_put(&spec, "---\nproject: py_bundle\n---\n\n# Imported Python package\n\n");
    unsigned helpers = bundle->helpers | (bundle->reexports_version ? HOST_ONLY : 0);
    md_buf_put(&spec, function_heading(helpers));
    size_t line = 10;
    put_helpers(&spec, bundle->helpers, bundle->time_code.data, &line);
    if (bundle->reexports_version && bundle->version.length)
        md_buf_printf(&spec, "def python_package_version() -> str:\n    return %s\n\n", bundle->version.data);
    md_buf_putn(&spec, bundle->functions.data, bundle->functions.length);
    md_buf_put(&spec, "```\n\n## Main\n\n```mdcode\npass\n```\n");
    MdCheckError error = {0};
    bool ok = validate_spec(arena, output, &spec, helpers, &error);
    if (!ok && error.message) {
        fprintf(stderr, "error: could not bundle imported functions at line %zu: %s\n", error.line, error.message);
    }
    if (ok) {
        ok = write_output(md_format(arena, "%s/bundle.mdcode", output), &spec);
        if (ok) md_buf_put(report, "\n## Bundle\n\n`bundle.mdcode` combines the checked functions with a no-op Main.\n");
    }
    md_buf_free(&spec);
    return ok;
}

static bool import_file(const char *input, const char *relative, const char *output, const MdSourceMessages *messages,
                        const MdImportCatalogs *catalogs, MdBuf *report, Coverage *total, Bundle *bundle) {
    MdArena arena = {0};
    MdBuf source = {0}, spec = {0};
    Module module = {0};
    const char *original = md_format(&arena, "%s/original/%s", output, relative);
    bool ok = read_python(input, &source) && write_output(original, &source);
    if (!ok) goto cleanup;

    ++total->files;
    md_buf_printf(report, "\n## %s\n\nOriginal stored under `original/`.\n\n",
                  py_str_repr(&arena, relative, strlen(relative)));
    PySyntaxError error = {0};
    PyNode *tree = parse_python(&arena, &source, &error);
    if (!tree) {
        ++total->partial;
        md_buf_printf(report, "- Line %d, retained whole file: %s. No spec emitted.\n", error.lineno, error.msg);
        goto cleanup;
    }
    convert_module(&arena, tree, messages, catalogs, input, &module, report);
    char *project = project_name(&arena, relative);
    ok = check_spec(&arena, output, project, &module, &spec, report);
    if (!ok) goto cleanup;
    if (bundle && !append_bundle(bundle, &module, tree, relative)) {
        ok = false;
        goto cleanup;
    }

    size_t converted = 0, adapted = 0;
    for (size_t i = 0; i < module.routines.count; ++i) {
        const Routine *routine = &module.routines.items[i];
        const char *name = routine->node->u.FunctionDef.name;
        if (routine->issue.message) {
            md_buf_printf(report, "- Line %d, retained `%s`: %s.\n", routine->issue.line, name, routine->issue.message);
        } else if (routine->adapter) {
            ++adapted;
            md_buf_printf(report, "- Line %d, adapted `%s` as `%s`: ",
                          routine->node->lineno, name, routine->adapter);
            if (routine->state) {
                md_buf_printf(report, "pass `%s` explicitly. An unmatched key yields the original fallback.\n",
                              routine->state);
            } else if (routine->formatting == MD_PY_NUMBER_LOCALIZED) {
                ++total->formatting;
                md_buf_put(report, "localized formatting accepts a locale key and optional precision or format.\n");
            } else if (routine->formatting == MD_PY_TIME) {
                ++total->time;
                md_buf_put(report, "pass calendar or duration components and a locale key explicitly.\n");
            } else if (routine->formatting == MD_PY_LIST) {
                ++total->lists;
                md_buf_put(report, "pass the text of each item in order, then finish the list with its last item.\n");
            } else if (routine->formatting == MD_PY_LOCALE) {
                md_buf_put(report, "keep the returned locale key in the caller and pass it to localized functions.\n");
            } else if (routine->formatting == MD_PY_NUMBER_SIZE || routine->formatting == MD_PY_NUMBER_FORMAT) {
                ++total->other_format;
                if (routine->formatting == MD_PY_NUMBER_SIZE) ++total->sizes;
                md_buf_put(report, "formatting options are available on the typed adapters.\n");
            } else if (routine->formatting != MD_PY_NUMBER_NONE) {
                ++total->notation;
                md_buf_put(report, routine->formatting == MD_PY_NUMBER_FRACTION
                    ? "fractions and mixed numbers with denominators up to 1000.\n"
                    : "scientific notation with nonnegative precision defaulting to 2.\n");
            } else {
                ++total->integer_adapters;
                md_buf_put(report, "signed 64-bit integer inputs.");
                if (routine->numeric) {
                    ++total->numeric_adapters;
                    md_buf_printf(report, " Also emits `%s_int_locale`, `%s_float`, and `%s_text` with an explicit locale.",
                                  name, name, name);
                }
                if (routine->source_messages) md_buf_put(report, " Unmatched messages use their source text.");
                md_buf_putc(report, '\n');
            }
        } else {
            ++converted;
            md_buf_printf(report, "- Line %d, translated `%s`.\n", routine->node->lineno, name);
        }
    }
    total->functions += module.routines.count;
    total->converted += converted;
    total->adapted += adapted;
    if (module.retained_main || converted != module.routines.count) ++total->partial;
    bool script = module.main.count && !module.retained_main;
    if (script) ++total->scripts;
    if (converted || adapted || script) {
        const char *relative_spec = md_format(&arena, "specs/%.*s.mdcode", (int)(strlen(relative) - 3), relative);
        ok = write_output(md_format(&arena, "%s/%s", output, relative_spec), &spec);
        if (ok) {
            ++total->specs;
            md_buf_printf(report, "\nSpec: %s. Main: %s.\n", py_str_repr(&arena, relative_spec, strlen(relative_spec)),
                          script ? "translated" : "no-op");
        }
    } else {
        md_buf_put(report, "\nNo scalar code was emitted.\n");
    }
cleanup:
    md_vec_free(&module.routines);
    md_vec_free(&module.main);
    md_buf_free(&source);
    md_buf_free(&spec);
    md_arena_free(&arena);
    return ok;
}

bool md_import_python(const char *input, const char *output, const MdPythonImportOptions *options) {
    MdPathKind kind = md_host_path_kind(input);
    if (kind == MD_PATH_ERROR) return io_error(input);
    MdArena arena = {0};
    Paths files = {0};
    MdImportCatalogs catalogs = {0};
    const MdSourceMessages *messages = &options->messages;
    MdBuf report = {0};
    Directory directory = {&arena, input, "", &files, true};
    if (kind == MD_PATH_DIRECTORY) {
        if (!md_host_list(input, collect_path, &directory)) directory.ok = io_error(input);
    } else if (kind == MD_PATH_FILE && md_ends_with(input, ".py")) {
        md_vec_push(&files, basename_of(input));
    }
    bool ok = directory.ok;
    if (ok && !files.count) {
        fprintf(stderr, "%s: error: expected a .py file or a directory containing .py files\n", input);
        ok = false;
    }
    for (size_t i = 0; ok && i < options->catalog_paths.count; ++i) {
        MdImportCatalog catalog;
        ok = md_import_catalog(&arena, options->catalog_paths.items[i], &catalog);
        for (size_t j = 0; ok && j < catalogs.count; ++j) {
            if (md_equal(catalog.locale, catalogs.items[j].locale)) {
                fprintf(stderr, "error: duplicate import catalog locale '%s'\n", catalog.locale);
                ok = false;
            }
        }
        if (ok) md_vec_push(&catalogs, catalog);
    }
    if (ok && !md_host_new_directory(output)) {
        ok = io_error(output);
        if (errno == EEXIST) fputs("  hint: choose a new directory for the import results\n", stderr);
    }

    Coverage total = {0};
    Bundle bundle = {0};
    if (ok) {
        qsort(files.items, files.count, sizeof *files.items, compare_paths);
        for (size_t i = 0; ok && i < files.count; ++i) {
            const char *relative = files.items[i];
            const char *path = kind == MD_PATH_FILE ? input : md_format(&arena, "%s/%s", input, relative);
            ok = import_file(path, relative, output, messages, &catalogs, &report, &total, options->bundle ? &bundle : NULL);
        }
    }
    if (ok && options->bundle) ok = write_bundle(&arena, output, &bundle, &report);
    md_buf_free(&bundle.functions);
    md_buf_free(&bundle.time_code);
    md_buf_free(&bundle.version);
    if (ok) {
        MdBuf summary = {0};
        md_buf_printf(&summary, "# Python import report\n\n"
                      "- Files inspected: %zu\n- Specs emitted: %zu\n"
                      "- Top-level functions translated: %zu of %zu parsed\n"
                      "- Top-level functions adapted with explicit state: %zu\n"
                      "- Top-level functions adapted for integer inputs: %zu\n"
                      "- Top-level functions with float and numeric text adapters: %zu\n"
                      "- Top-level functions adapted for localized number formatting: %zu\n"
                      "- Top-level functions adapted for fractional and scientific notation: %zu\n"
                      "- Top-level functions adapted for other numeric formatting: %zu\n"
                      "- Top-level functions adapted for calendar and duration formatting: %zu\n"
                      "- Top-level functions adapted for list formatting: %zu\n"
                      "- Top-level functions with emitted code: %zu of %zu parsed\n"
                      "- Files with translated Main: %zu\n- Files with retained code: %zu\n\n"
                      "Original Python files are copied byte for byte. Each emitted spec passed the "
                      "standalone checker. Runtime parity has to be tested separately.\n",
                      total.files, total.specs, total.converted, total.functions,
                      total.adapted - total.integer_adapters - total.formatting - total.notation - total.other_format - total.time - total.lists,
                      total.integer_adapters, total.numeric_adapters + total.formatting + total.notation + total.sizes,
                      total.formatting, total.notation, total.other_format, total.time, total.lists,
                      total.converted + total.adapted, total.functions, total.scripts, total.partial);
        if (messages->count) {
            md_buf_put(&summary, "\nConfigured source-message bindings:\n\n");
            for (size_t i = 0; i < messages->count; ++i) md_buf_printf(&summary, "- `%s`\n", messages->items[i]);
        }
        if (catalogs.count) {
            md_buf_put(&summary, "\nEmbedded catalog locales:\n\n");
            for (size_t i = 0; i < catalogs.count; ++i) md_buf_printf(&summary, "- `%s`\n", catalogs.items[i].locale);
        }
        md_buf_putn(&summary, report.data, report.length);
        const char *path = md_format(&arena, "%s/import_report.md", output);
        ok = write_output(path, &summary);
        if (ok) printf("Emitted code for %zu of %zu parsed top-level functions (%zu adapted) into %zu spec(s). See %s\n",
                       total.converted + total.adapted, total.functions, total.adapted, total.specs, path);
        md_buf_free(&summary);
    }
    md_buf_free(&report);
    md_vec_free(&catalogs);
    md_vec_free(&files);
    md_arena_free(&arena);
    return ok;
}
