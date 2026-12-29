/* Algodown core -> Python: the reference semantics (the other backends match what this prints). A port of the
 * reference compiler's languages/python/backend.py. What is written here must mean the same to every Python since
 * 3.9: type variables are typing.TypeVar, not `[T]` (3.12), and `match` on an enum is if/elif, not `match` (3.10).
 * What only a later version needs goes in a module, runtime/mdc_python_<major>_<minor>.py (version_modules). */
#include "../../core/backend.h"
#include <ctype.h>
#include <stdio.h>
#include "runtime_files.h"

typedef struct {
    MdArena *A;
    const IrModule *m;
    const char *spec;
    KWriter *w;
    IrStrs helpers;
    bool uses_math;
    const MdMap *clashes;        /* the names that own() changes; NULL: all of PYTHON_NAMES */
} Py;

typedef struct {
    const char *s;
    int p;
} Ex;

static const char *type_py(MdArena *A, const IrType *t) {
    switch (t->kind) {
    case TY_PRIM: return t->name;
    case TY_LIST: return md_format(A, "list[%s]", type_py(A, t->elem));
    case TY_DICT: return md_format(A, "dict[%s, %s]", type_py(A, t->elem), type_py(A, t->value));
    case TY_SET: return md_format(A, "set[%s]", type_py(A, t->elem));
    case TY_OPT: return md_format(A, "%s | None", type_py(A, t->elem));
    case TY_NAMED: {
        if (!t->nargs) return t->name;
        IrStrs args = {0};
        for (size_t i = 0; i < t->nargs; ++i) md_vec_push(&args, type_py(A, t->args[i]));
        const char *joined = kit_join(A, &args, ", ");
        md_vec_free(&args);
        if (ir_is_tuple_name(t->name)) return md_format(A, "tuple[%s]", joined);
        return md_format(A, "%s[%s]", t->name, joined);
    }
    case TY_VAR: return t->name;
    case TY_FUNC: {
        IrStrs ps = {0};
        for (size_t i = 0; i < t->nargs; ++i) md_vec_push(&ps, type_py(A, t->args[i]));
        const char *out = md_format(A, "Callable[[%s], %s]", kit_join(A, &ps, ", "), type_py(A, t->elem));
        md_vec_free(&ps);
        return out;
    }
    default: return "object";
    }
}

static const char *e(Py *b, const IrNode *x, int prec);
static Ex e_(Py *b, const IrNode *x);
static void block(Py *b, const IrList *stmts);
static const char *step_arg(Py *b, const IrNode *step, bool constant);

/* ------------------------------------------------------------------------------------------------ helpers */

static const char *const HELPER_I64 =
    "def _mdc_i64(value: int) -> int:\n"
    "    if not -9223372036854775808 <= value <= 9223372036854775807:\n"
    "        sys.exit(\"error: integer overflow\")\n"
    "    return value";
/* range() raises a ValueError on a zero step; the other targets print this error. */
static const char *const HELPER_STEP =
    "def _mdc_step(step: int) -> int:\n"
    "    if step == 0:\n"
    "        sys.exit(\"error: range() step must not be zero\")\n"
    "    return step";
static const char *const HELPER_ISUM =
    "def _mdc_isum(values) -> int:\n"
    "    result = 0\n"
    "    for value in values:\n"
    "        result = _mdc_i64(result + value)\n"
    "    return result";
/* int() and float() of text read only what school mathematics writes (docs/semantics.md, "Numbers"); Python's
 * own also read nan, inf, 1_000, .5 and other scripts' digits. */
static const char *const HELPER_TEXT =
    "def _mdc_int(text: str) -> int:\n"
    "    t = text.strip(\" \\t\\r\\n\")\n"
    "    if not _mdc_number(t, True) or len(t.lstrip(\"+-\").lstrip(\"0\")) > 19 or not -2**63 <= int(t) < 2**63:\n"
    "        sys.exit(f\"error: invalid int: '{text}'\")\n"
    "    return int(t)\n"
    "\n"
    "\n"
    "def _mdc_float(text: str) -> float:\n"
    "    if not _mdc_number(text, False) or math.isinf(float(text)):\n"
    "        sys.exit(f\"error: invalid float: '{text}'\")\n"
    "    return float(text)\n"
    "\n"
    "\n"
    "def _mdc_number(text: str, whole: bool) -> bool:\n"
    "    pattern = r\"[ \\t\\r\\n]*[+-]?[0-9]+\" + (\"\" if whole else r\"(\\.[0-9]+)?([eE][+-]?[0-9]+)?\") + r\"[ \\t\\r\\n]*\"\n"
    "    return re.fullmatch(pattern, text) is not None";
/* Built-in sum can compensate for rounding, depending on the interpreter. */
static const char *const HELPER_FSUM =
    "def _mdc_fsum(values) -> float:\n"
    "    total = 0.0\n"
    "    for value in values:\n"
    "        total += value\n"
    "    return total";
/* Python repr escapes additional Unicode characters depending on its Unicode database. */
static const char *const HELPER_REPR =
    "def _mdc_repr(value) -> str:\n"
    "    if isinstance(value, str):\n"
    "        quote = '\"' if \"'\" in value and '\"' not in value else \"'\"\n"
    "        text = value.replace(\"\\\\\", \"\\\\\\\\\").replace(quote, \"\\\\\" + quote)\n"
    "        return quote + text.replace(\"\\n\", \"\\\\n\").replace(\"\\r\", \"\\\\r\").replace(\"\\t\", \"\\\\t\") + quote\n"
    "    if isinstance(value, list):\n"
    "        return \"[\" + \", \".join(map(_mdc_repr, value)) + \"]\"\n"
    "    if isinstance(value, tuple):\n"
    "        return \"(\" + \", \".join(map(_mdc_repr, value)) + (\",)\" if len(value) == 1 else \")\")\n"
    "    if isinstance(value, dict):\n"
    "        pairs = (_mdc_repr(k) + \": \" + _mdc_repr(v) for k, v in value.items())\n"
    "        return \"{\" + \", \".join(pairs) + \"}\"\n"
    "    return repr(value)\n"
    "\n"
    "\n"
    "def _mdc_str(value) -> str:\n"
    "    if isinstance(value, (list, tuple, dict)):\n"
    "        return _mdc_repr(value)\n"
    "    return str(value)";
static const char *const HELPER_IPOW =
    "def _ipow(base: int, exp: int) -> int:\n"
    "    \"\"\"int ** int stays an int; a negative exponent stops the program (as in every Algodown target).\"\"\"\n"
    "    if exp < 0:\n"
    "        raise ValueError(\"negative exponent for an int power\")\n"
    "    result = 1\n"
    "    while exp:\n"
    "        if exp & 1:\n"
    "            result = _mdc_i64(result * base)\n"
    "        exp >>= 1\n"
    "        if exp:\n"
    "            base = _mdc_i64(base * base)\n"
    "    return result";
static const char *const HELPER_COPY =
    "def _copy(value):\n"
    "    \"\"\"copy(x): lists and dicts are copied all the way down; objects inside are shared.\"\"\"\n"
    "    if isinstance(value, list):\n"
    "        return [_copy(v) for v in value]\n"
    "    if isinstance(value, dict):\n"
    "        return {k: _copy(v) for k, v in value.items()}\n"
    "    if isinstance(value, tuple):\n"
    "        return tuple(_copy(v) for v in value)\n"
    "    if isinstance(value, set):\n"
    "        return set(value)\n"
    "    return value";

/* Input, arguments and files (docs/language.md): UTF-8 everywhere, no newline translation. */
static const char *const HELPER_IO =
    "def read_line() -> str | None:\n"
    "    \"\"\"The next line of standard input without its line ending (\\n or \\r\\n), or None at the end.\"\"\"\n"
    "    sys.stdout.flush()\n"
    "    line = sys.stdin.buffer.readline()\n"
    "    if not line:\n"
    "        return None\n"
    "    if line.endswith(b\"\\n\"):\n"
    "        line = line[:-1]\n"
    "    if line.endswith(b\"\\r\"):\n"
    "        line = line[:-1]\n"
    "    return line.decode(\"utf-8\")\n"
    "\n"
    "\n"
    "def arguments() -> list[str]:\n"
    "    return sys.argv[1:]\n"
    "\n"
    "\n"
    "def _stop(message: str) -> None:\n"
    "    sys.stdout.flush()\n"
    "    print(f\"error: {message}\", file=sys.stderr)\n"
    "    sys.exit(1)\n"
    "\n"
    "\n"
    "def read_text(path: str) -> str:\n"
    "    \"\"\"The whole file, exactly as stored; a file that can't be read stops the program.\"\"\"\n"
    "    try:\n"
    "        with open(path, \"rb\") as f:\n"
    "            return f.read().decode(\"utf-8\")\n"
    "    except OSError:\n"
    "        _stop(f\"can't read {path}\")\n"
    "        raise\n"
    "\n"
    "\n"
    "def write_text(path: str, text: str) -> None:\n"
    "    \"\"\"Creates or replaces the file; a file that can't be written stops the program.\"\"\"\n"
    "    try:\n"
    "        with open(path, \"wb\") as f:\n"
    "            f.write(text.encode(\"utf-8\"))\n"
    "    except OSError:\n"
    "        _stop(f\"can't write {path}\")\n"
    "\n"
    "\n"
    "def file_exists(path: str) -> bool:\n"
    "    return os.path.isfile(path)";

/* ------------------------------------------------------------------------------------------------ declarations */

/* Python's own names that the generated code uses. With a variable named `list`, the code for copying a list would call the
 * variable, so a function, parameter or variable gets a trailing underscore where both meet (see find_clashes). Everywhere
 * else it keeps its name: a library's callers may pass `sum=...`. */
static const char *const PYTHON_NAMES[] = {
    "abs", "arguments", "dict", "exit", "file_exists", "float", "int", "isinstance", "len", "list", "map", "math", "max",
    "min", "object", "open", "os", "print", "range", "re", "read_line", "read_text", "repr", "round", "set", "sorted",
    "staticmethod", "str", "sum", "super", "sys", "tuple", "typing", "write_text", NULL};

static const char *own(Py *b, const char *name) {
    for (size_t i = 0; PYTHON_NAMES[i]; ++i)
        if (IS(PYTHON_NAMES[i], name) && (!b->clashes || md_map_has(b->clashes, name))) return md_format(b->A, "%s_", name);
    return name;
}

static const char *own_all(Py *b, const IrStrs *names) {
    IrStrs out = {0};
    for (size_t i = 0; i < names->count; ++i) md_vec_push(&out, own(b, names->items[i]));
    const char *s = kit_join(b->A, &out, ", ");
    md_vec_free(&out);
    return s;
}

/* A function of the document. Native code defines its function under the name in the document. */
static const char *function_name(Py *b, const char *name) {
    const IrFunc *f = md_map_get(&b->m->funcs, name);
    return f && f->native ? name : own(b, name);
}

static const char *typed_param(Py *b, const IrParam *p, const char *name) {
    const char *s = md_format(b->A, "%s: %s", name, type_py(b->A, p->type));
    return p->default_ ? md_format(b->A, "%s = %s", s, e(b, p->default_, 0)) : s;
}

static const char *param(Py *b, const IrParam *p) { return typed_param(b, p, own(b, p->name)); }

/* exact: the names are a constructor's fields or a native function's parameters, which keep their names. */
static const char *call_args(Py *b, const IrList *args, const IrKws *kw, bool exact) {
    IrStrs out = {0};
    if (!kw->count) {
        for (size_t i = 0; i < args->count; ++i) md_vec_push(&out, e(b, args->items[i], 0));
    } else {
        bool skipped = false;
        for (size_t i = 0; i < args->count && i < kw->count; ++i) {
            const char *how = kw->items[i].how;
            if (IS(how, "default")) skipped = true;
            else if (IS(how, "kw") || skipped)
                md_vec_push(&out, md_format(b->A, "%s=%s", exact ? kw->items[i].name : own(b, kw->items[i].name), e(b, args->items[i], 0)));
            else
                md_vec_push(&out, e(b, args->items[i], 0));
        }
    }
    const char *s = kit_join(b->A, &out, ", ");
    md_vec_free(&out);
    return s;
}

/* The global that holds a type variable. A class or a constant of the program may have the same name. */
static const char *variable_name(Py *b, const char *name) {
    const IrModule *m = b->m;
    bool taken = md_map_has(&m->classes, name) || md_map_has(&m->enums, name) || md_map_has(&m->funcs, name) ||
                 md_map_has(&m->consts, name);
    return taken ? md_format(b->A, "_mdc_%s", name) : name;
}

/* A type in code that runs (a base class) rather than in an annotation, which Python doesn't evaluate here: before
 * Python 3.10, `int | None` can't be evaluated. */
static const char *type_run(Py *b, const IrType *t) {
    MdArena *A = b->A;
    IrStrs args = {0};
    for (size_t i = 0; i < t->nargs; ++i) md_vec_push(&args, type_run(b, t->args[i]));
    const char *joined = kit_join(A, &args, ", "), *out;
    md_vec_free(&args);
    switch (t->kind) {
    case TY_LIST: return md_format(A, "list[%s]", type_run(b, t->elem));
    case TY_DICT: return md_format(A, "dict[%s, %s]", type_run(b, t->elem), type_run(b, t->value));
    case TY_SET: return md_format(A, "set[%s]", type_run(b, t->elem));
    case TY_OPT: return md_format(A, "typing.Optional[%s]", type_run(b, t->elem));
    case TY_NAMED:
        out = ir_is_tuple_name(t->name) ? "tuple" : t->name;
        return t->nargs ? md_format(A, "%s[%s]", out, joined) : out;
    case TY_VAR: return variable_name(b, t->name);
    default: return type_py(A, t);   /* a function type is never an argument of a class */
    }
}

/* The runtime's version modules. The program is one file, so it carries them all and each Python runs the ones that are
 * not newer than itself. */
static const char *version_modules(MdArena *A) {
    MdBuf out = {0};
    BkModule module;
    for (const BkModule *last = NULL;
         bk_next_module(md_runtime_files, MD_RUNTIME_FILE_COUNT, "mdc_python_", ".py", last, &module); last = &module) {
        md_buf_printf(&out, "if sys.version_info >= (%d, %d):\n", module.major, module.minor);
        for (const char *p = module.file->text; *p;) {
            size_t n = strcspn(p, "\n");
            if (n) md_buf_printf(&out, "    %.*s", (int)n, p);
            md_buf_put(&out, "\n");
            p += n + (p[n] == '\n');
        }
        md_buf_put(&out, "\n");
    }
    const char *text = out.length ? md_strdup(A, out.data) : "";
    md_buf_free(&out);
    return text;
}

static void type_variables(const IrStrs *tparams, IrStrs *out) {
    for (size_t i = 0; i < tparams->count; ++i) {
        bool have = false;
        for (size_t j = 0; j < out->count; ++j) have = have || IS(out->items[j], tparams->items[i]);
        if (!have) md_vec_push(out, tparams->items[i]);
    }
}

static void doc_lines(Py *b, const char *doc) {
    if (!doc || !*doc) return;
    IrStrs lines = {0};
    kit_doc_comment(b->A, doc, "py", &lines);
    for (size_t i = 0; i < lines.count; ++i) kw_put(b->w, lines.items[i]);
    md_vec_free(&lines);
}

static void func(Py *b, const IrFunc *f) {
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&ps, param(b, f->params.items[i]));
    kw(b->w, "def %s(%s) -> %s:", own(b, f->name), kit_join(b->A, &ps, ", "),
       type_py(b->A, f->ret));
    md_vec_free(&ps);
    kw_in(b->w);
    doc_lines(b, f->doc);
    block(b, &f->body);
    kw_out(b->w);
}

static void method(Py *b, const IrFunc *f) {
    if (f->static_) kw_put(b->w, "@staticmethod");
    if (f->abstract) kw_put(b->w, "@abstractmethod");
    IrStrs ps = {0};
    if (!f->static_) md_vec_push(&ps, "self");
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&ps, param(b, f->params.items[i]));
    kw(b->w, "def %s(%s) -> %s:", f->name, kit_join(b->A, &ps, ", "),
       type_py(b->A, f->ret));
    md_vec_free(&ps);
    kw_in(b->w);
    doc_lines(b, f->doc);
    if (f->abstract) kw_put(b->w, "...");
    else block(b, &f->body);
    kw_out(b->w);
}

static void rules(Py *b, const IrClass *c) {
    KitRules checks = {0};
    kit_rule_checks(b->A, c, &checks);
    for (size_t i = 0; i < checks.count; ++i) {
        const IrField *f = checks.items[i].field;
        const char *kind = checks.items[i].kind;
        const char *v = md_format(b->A, "self.%s", f->name);
        const char *cond;
        if (IS(kind, "required")) {
            cond = md_format(b->A, "len(%s) == 0", v);
        } else if (IS(kind, "lo")) {
            cond = md_format(b->A, "%s %s %s", v, f->lo_strict ? "<=" : "<", kit_bound(b->A, f, f->lo));
        } else if (IS(kind, "hi")) {
            cond = md_format(b->A, "%s %s %s", v, f->hi_strict ? ">=" : ">", kit_bound(b->A, f, f->hi));
        } else {
            IrStrs reprs = {0};
            for (size_t j = 0; j < f->one_of.count; ++j) md_vec_push(&reprs, kit_repr_str(b->A, f->one_of.items[j]));
            cond = md_format(b->A, "%s not in (%s,)", v, kit_join(b->A, &reprs, ", "));
            md_vec_free(&reprs);
        }
        kw(b->w, "if %s:", cond);
        kw(b->w, "    raise MdcError(%s)", kit_repr_str(b->A, checks.items[i].message));
    }
    md_vec_free(&checks);
}

/* Only quoted strings need a portable representation. Record fields are
 * handled by their own generated __repr__ methods. */
static bool quoted_text(const IrType *t, bool quoted) {
    if (t->kind == TY_VAR) return true;
    if (t->kind == TY_OPT) return quoted_text(t->elem, quoted);
    if (t->kind == TY_LIST) return quoted_text(t->elem, true);
    if (t->kind == TY_DICT) return quoted_text(t->elem, true) || quoted_text(t->value, true);
    if (ir_is_tuple(t))
        for (size_t i = 0; i < t->nargs; ++i)
            if (quoted_text(t->args[i], true)) return true;
    return quoted && ir_teq(t, T_STR);
}

static bool inherits_str(Py *b, const IrClass *c) {
    IrClass *owner = NULL;
    return ir_find_method(b->m, c->name, "__str__", &owner, NULL) && !IS(owner->name, c->name);
}

static void cls(Py *b, const IrClass *c) {
    MdArena *A = b->A;
    IrStrs bases = {0};
    IrTypes deps = {0};
    if (c->base) md_vec_push(&deps, c->base);
    for (size_t i = 0; i < c->interfaces.count; ++i) md_vec_push(&deps, c->interfaces.items[i]);
    for (size_t i = 0; i < deps.count; ++i) md_vec_push(&bases, type_run(b, deps.items[i]));
    if (c->abstract) {
        bool abstract_base = false;
        for (size_t i = 0; i < deps.count; ++i) {
            IrClass *d = ir_class(b->m, deps.items[i]->name);
            if (d && d->abstract) abstract_base = true;
        }
        if (!abstract_base) md_vec_push(&bases, "ABC");
    }
    md_vec_free(&deps);
    if (c->tparams.count) {
        IrStrs names = {0};
        for (size_t i = 0; i < c->tparams.count; ++i) md_vec_push(&names, variable_name(b, c->tparams.items[i]));
        md_vec_push(&bases, md_format(A, "typing.Generic[%s]", kit_join(A, &names, ", ")));
        md_vec_free(&names);
    }
    bool record = ir_is_record(c), interface = ir_is_interface(c);
    if (record) kw_put(b->w, "@dataclass(frozen=True, repr=False)");
    kw(b->w, "class %s%s:", c->name, bases.count ? md_format(A, "(%s)", kit_join(A, &bases, ", ")) : "");
    md_vec_free(&bases);
    kw_in(b->w);
    if (c->doc && *c->doc) {
        doc_lines(b, c->doc);
        kw_empty(b->w);
    }
    IrFields all = {0}, order = {0};
    if (!interface) ir_all_fields(b->m, c->name, &all);
    for (size_t i = 0; i < all.count; ++i)
        if (!all.items[i]->default_) md_vec_push(&order, all.items[i]);
    for (size_t i = 0; i < all.count; ++i)
        if (all.items[i]->default_) md_vec_push(&order, all.items[i]);
    bool wrote = false;
    KitRules checks = {0};
    kit_rule_checks(A, c, &checks);
    if (record) {
        for (size_t i = 0; i < order.count; ++i) {
            IrField *f = order.items[i];
            /* dataclass() rejects a list, dict or set as a default: each record gets its own. */
            const char *value = !f->default_ ? "" : ir_is_collection(f->type)
                ? md_format(A, " = _mdc_field(default_factory=lambda: %s)", e(b, f->default_, 0))
                : md_format(A, " = %s", e(b, f->default_, 0));
            kw(b->w, "%s: %s%s", f->name, type_py(A, f->type), value);
        }
        wrote = order.count > 0;
        if (checks.count || c->post_init) {
            kw_empty(b->w);
            kw_put(b->w, "def __post_init__(self) -> None:");
            kw_in(b->w);
            rules(b, c);
            if (c->post_init) block(b, &c->post_init->body);
            kw_out(b->w);
        }
    } else if (!interface) {
        IrStrs params = {0};
        md_vec_push(&params, "self");
        for (size_t i = 0; i < order.count; ++i) {
            IrField *f = order.items[i];
            if (!f->default_) md_vec_push(&params, md_format(A, "%s: %s", f->name, type_py(A, f->type)));
            else if (ir_is_collection(f->type))
                md_vec_push(&params, md_format(A, "%s: %s | None = None", f->name, type_py(A, f->type)));
            else
                md_vec_push(&params, md_format(A, "%s: %s = %s", f->name, type_py(A, f->type), e(b, f->default_, 0)));
        }
        if (c->fields.count || !c->base || c->post_init || checks.count) {
            kw(b->w, "def __init__(%s) -> None:", kit_join(A, &params, ", "));
            kw_in(b->w);
            if (c->base) {
                IrFields base_fields = {0};
                ir_all_fields(b->m, c->base->name, &base_fields);
                IrStrs args = {0};
                for (size_t i = 0; i < base_fields.count; ++i)
                    md_vec_push(&args, md_format(A, "%s=%s", base_fields.items[i]->name, base_fields.items[i]->name));
                kw(b->w, "super().__init__(%s)", kit_join(A, &args, ", "));
                md_vec_free(&args);
                md_vec_free(&base_fields);
            }
            for (size_t i = 0; i < c->fields.count; ++i) {
                IrField *f = c->fields.items[i];
                if (f->default_ && ir_is_collection(f->type))
                    kw(b->w, "self.%s = %s if %s is not None else %s", f->name, f->name, f->name, e(b, f->default_, 0));
                else
                    kw(b->w, "self.%s = %s", f->name, f->name);
            }
            rules(b, c);
            if (c->post_init) block(b, &c->post_init->body);
            if (!c->fields.count && !c->base && !c->post_init) kw_put(b->w, "pass");
            kw_out(b->w);
            wrote = true;
        }
        md_vec_free(&params);
    }
    md_map_each(&c->methods, me) {
        if (wrote) kw_empty(b->w);
        method(b, me->value);
        wrote = true;
    }
    if (!interface && !md_map_has(&c->methods, "__str__") && !inherits_str(b, c)) {
        if (wrote) kw_empty(b->w);
        kw_put(b->w, "def __repr__(self) -> str:");
        IrStrs parts = {0};
        for (size_t i = 0; i < all.count; ++i) {
            IrField *field = all.items[i];
            const IrType *t = field->type;
            if (quoted_text(t, true)) {
                kit_add(&b->helpers, "repr");
                md_vec_push(&parts, md_format(A, "%s={_mdc_repr(self.%s)}", field->name, field->name));
            } else md_vec_push(&parts, md_format(A, "%s={self.%s!r}", field->name, field->name));
        }
        kw(b->w, "    return f\"%s(%s)\"", c->name, kit_join(A, &parts, ", "));
        md_vec_free(&parts);
        wrote = true;
    } else if (md_map_has(&c->methods, "__str__")) {
        kw_empty(b->w);
        kw_put(b->w, "__repr__ = __str__");
        wrote = true;
    }
    if (!wrote) kw_put(b->w, "pass");
    kw_out(b->w);
    kw_blank(b->w);
    kw_blank(b->w);
    md_vec_free(&checks);
    md_vec_free(&all);
    md_vec_free(&order);
}

static void enum_(Py *b, const IrEnum *en) {
    kw(b->w, "class %s(Enum):", en->name);
    kw_in(b->w);
    if (en->doc && *en->doc) {
        doc_lines(b, en->doc);
        kw_empty(b->w);
    }
    for (size_t i = 0; i < en->members.count; ++i)
        kw(b->w, "%s = %lld", en->members.items[i].name, (long long)en->members.items[i].value);
    kw_empty(b->w);
    kw_put(b->w, "def __repr__(self) -> str:");
    kw_put(b->w, "    return f\"{type(self).__name__}.{self.name}\"");
    kw_empty(b->w);
    kw_put(b->w, "__str__ = __repr__");
    kw_out(b->w);
    kw_blank(b->w);
    kw_blank(b->w);
}

/* ------------------------------------------------------------------------------------------------ statements */

static const char *bare(Py *b, const IrNode *x) {
    if (x->k == IR_NEW && ir_is_tuple_name(x->cls)) {
        IrStrs parts = {0};
        for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&parts, e(b, x->args.items[i], 0));
        const char *s = kit_join(b->A, &parts, ", ");
        md_vec_free(&parts);
        return s;
    }
    return e(b, x, 0);
}

static bool is_zero(const IrNode *x) {
    return x->k == IR_CONST && ((x->cv == CV_INT && x->i == 0) || (x->cv == CV_FLOAT && x->f == 0) ||
                                (x->cv == CV_BOOL && !x->b));
}

static void stmt(Py *b, const IrNode *s) {
    kw_source(b->w, "#", b->spec, s->line);
    MdArena *A = b->A;
    KWriter *w = b->w;
    switch (s->k) {
    case IR_VARDECL: kw(w, "%s: %s = %s", own(b, s->name), type_py(A, s->vtype), e(b, s->value, 0)); break;
    case IR_ASSIGN: kw(w, "%s = %s", e(b, s->target, 0), e(b, s->value, 0)); break;
    case IR_AUGASSIGN: {
        const IrNode *t = s->target;
        if (!ir_teq(t->ty, T_INT)) {
            kw(w, "%s %s= %s", e(b, t, 0), s->op, e(b, s->value, 0));
            break;
        }
        /* Capture the receiver and subscript once, before evaluating the RHS. */
        const char *place;
        if (t->k == IR_INDEX) {
            kw(w, "_mdc_obj, _mdc_key = %s, %s", e(b, t->obj, 0), e(b, t->index, 0));
            place = "_mdc_obj[_mdc_key]";
        } else if (t->k == IR_FIELDGET) {
            kw(w, "_mdc_obj = %s", e(b, t->obj, 0));
            place = md_format(A, "_mdc_obj.%s", t->name);
        } else place = e(b, t, 0);
        kit_add(&b->helpers, "i64");
        if (IS(s->op, "**")) {
            kit_add(&b->helpers, "ipow");
            kw(w, "%s = _ipow(%s, %s)", place, place, e(b, s->value, 0));
        } else kw(w, "%s = _mdc_i64(%s %s %s)", place, place, s->op, e(b, s->value, kit_prec(s->op) + 1));
        break;
    }
    case IR_EXPRSTMT: kw_put(w, e(b, s->expr, 0)); break;
    case IR_IF: {
        kw(w, "if %s:", e(b, s->cond, 0));
        kw_in(w);
        block(b, &s->then);
        kw_out(w);
        const IrList *rest = &s->orelse;
        while (rest->count == 1 && rest->items[0]->k == IR_IF) {
            kw_source(b->w, "#", b->spec, rest->items[0]->line);
            kw(w, "elif %s:", e(b, rest->items[0]->cond, 0));
            kw_in(w);
            block(b, &rest->items[0]->then);
            kw_out(w);
            rest = &rest->items[0]->orelse;
        }
        if (rest->count) {
            kw_put(w, "else:");
            kw_in(w);
            block(b, rest);
            kw_out(w);
        }
        break;
    }
    case IR_WHILE:
        kw(w, "while %s:", e(b, s->cond, 0));
        kw_in(w);
        block(b, &s->body);
        kw_out(w);
        break;
    case IR_FORRANGE: {
        IrStrs args = {0};
        bool step_one = s->has_step_const && s->step_const == 1;
        if (is_zero(s->start) && step_one) {
            md_vec_push(&args, e(b, s->stop, 0));
        } else {
            md_vec_push(&args, e(b, s->start, 0));
            md_vec_push(&args, e(b, s->stop, 0));
            if (!step_one) md_vec_push(&args, step_arg(b, s->step, s->has_step_const));
        }
        kw(w, "for %s in range(%s):", own(b, s->var), kit_join(A, &args, ", "));
        md_vec_free(&args);
        kw_in(w);
        block(b, &s->body);
        kw_out(w);
        break;
    }
    case IR_FOREACH:
        if (s->unpack.count) {
            kw(w, "for %s in %s:", kit_join(A, &s->unpack, ", "), e(b, s->iter, 0));
            IrList rest = {s->body.items + 1, s->body.count - 1, 0};   /* body[0] is the Unpack of the item */
            kw_in(w);
            block(b, &rest);
            kw_out(w);
        } else {
            const char *it = e(b, s->iter, 0);
            const char *src = it;
            if (IS(s->kind, "values")) src = md_format(A, "%s.values()", it);
            else if (IS(s->kind, "items")) src = md_format(A, "%s.items()", it);
            kw(w, "for %s in %s:", own_all(b, &s->vars), src);
            kw_in(w);
            block(b, &s->body);
            kw_out(w);
        }
        break;
    case IR_UNPACK: kw(w, "%s = %s", own_all(b, &s->names), bare(b, s->value)); break;
    case IR_BREAK: kw_put(w, "break"); break;
    case IR_CONTINUE: kw_put(w, "continue"); break;
    case IR_RETURN:
        if (s->value) kw(w, "return %s", bare(b, s->value));
        else kw_put(w, "return");
        break;
    case IR_ASSERT:
        kw(w, "assert %s%s", e(b, s->cond, 0), s->msg ? md_format(A, ", %s", e(b, s->msg, 0)) : "");
        break;
    case IR_RAISE: kw(w, "raise MdcError(%s)", e(b, s->msg, 0)); break;
    case IR_TRY:
        kw_put(w, "try:");
        kw_in(w);
        block(b, &s->body);
        kw_out(w);
        kw(w, "except MdcError%s", s->var ? md_format(A, " as %s:", own(b, s->var)) : ":");
        kw_in(w);
        block(b, &s->handler);
        kw_out(w);
        break;
    case IR_MATCH: {
        /* The subject is worked out once. One name does for nested ones too: no case is tested after a body runs. */
        const char *subject = e(b, s->subject, PREC_CMP + 1);
        if (s->subject->k != IR_NAME) {
            kw(w, "_mdc_match = %s", e(b, s->subject, 0));
            subject = "_mdc_match";
        }
        MD_VEC(IrList *) seen = {0};
        for (size_t i = 0; i < s->cases.count; ++i) {
            IrList *body = s->cases.items[i].body;
            bool done = false, rest = false;
            for (size_t j = 0; j < seen.count; ++j) done = done || seen.items[j] == body;
            if (done) continue;
            IrStrs pats = {0};
            for (size_t j = 0; j < s->cases.count; ++j) {
                if (s->cases.items[j].body != body) continue;
                if (s->cases.items[j].name) md_vec_push(&pats, md_format(A, "%s.%s", s->enum_, s->cases.items[j].name));
                else rest = true;
            }
            const char *word = seen.count ? "elif" : "if";
            if (rest && seen.count) kw_put(w, "else:");
            else if (rest) kw_put(w, "if True:");
            else if (pats.count == 1) kw(w, "%s %s == %s:", word, subject, pats.items[0]);
            else kw(w, "%s %s in (%s):", word, subject, kit_join(A, &pats, ", "));
            md_vec_free(&pats);
            kw_in(w);
            block(b, body);
            kw_out(w);
            md_vec_push(&seen, body);
            if (rest) break;
        }
        md_vec_free(&seen);
        break;
    }
    default: break;
    }
}

static void block(Py *b, const IrList *stmts) {
    if (!stmts->count) kw_put(b->w, "pass");
    for (size_t i = 0; i < stmts->count; ++i) stmt(b, stmts->items[i]);
}

/* ------------------------------------------------------------------------------------------------ expressions */

static const char *e(Py *b, const IrNode *x, int prec) {
    Ex r = e_(b, x);
    return r.p < prec ? md_format(b->A, "(%s)", r.s) : r.s;
}

static const char *keyed_args(Py *b, const IrNode *xs, const IrNode *key, const IrNode *rev, const IrKws *kw) {
    IrStrs parts = {0};
    if (xs) md_vec_push(&parts, e(b, xs, 0));
    bool has_key = false, has_rev = false;
    for (size_t i = 0; i < kw->count; ++i) {
        if (IS(kw->items[i].name, "key")) has_key = true;
        if (IS(kw->items[i].name, "reverse")) has_rev = true;
    }
    if (has_key) md_vec_push(&parts, md_format(b->A, "key=%s", e(b, key, 0)));
    if (has_rev) md_vec_push(&parts, md_format(b->A, "reverse=%s", e(b, rev, 0)));
    const char *s = kit_join(b->A, &parts, ", ");
    md_vec_free(&parts);
    return s;
}

static const char *dunder_op(const char *name) {
    static const char *const table[][2] = {{"__add__", "+"}, {"__sub__", "-"}, {"__mul__", "*"}, {"__truediv__", "/"},
                                           {"__lt__", "<"}, {"__le__", "<="}, {"__gt__", ">"}, {"__ge__", ">="},
                                           {"__eq__", "=="}};
    for (size_t i = 0; i < sizeof table / sizeof *table; ++i)
        if (IS(name, table[i][0])) return table[i][1];
    return NULL;
}

static bool is_object(const Py *b, const IrType *t) {
    if (t->kind != TY_NAMED) return false;
    IrClass *c = ir_class(b->m, t->name);
    return c && !ir_is_record(c);
}

static bool nested(const IrType *t) {
    return ir_is_collection(t->kind == TY_LIST ? t->elem : t->value);
}

static const char *args_text(Py *b, const IrList *args) {
    IrStrs parts = {0};
    for (size_t i = 0; i < args->count; ++i) md_vec_push(&parts, e(b, args->items[i], 0));
    const char *s = kit_join(b->A, &parts, ", ");
    md_vec_free(&parts);
    return s;
}

/* A range step: one known only at run time goes through _mdc_step, which stops on zero as the other targets do. */
static const char *step_arg(Py *b, const IrNode *step, bool constant) {
    if (constant) return e(b, step, 0);
    kit_add(&b->helpers, "step");
    return md_format(b->A, "_mdc_step(%s)", e(b, step, 0));
}

static bool const_is(const IrNode *x, double v) {
    if (x->k != IR_CONST) return false;
    if (x->cv == CV_INT) return (double)x->i == v;
    if (x->cv == CV_FLOAT) return x->f == v;
    if (x->cv == CV_BOOL) return (x->b ? 1.0 : 0.0) == v;
    return false;
}

static const char *display(Py *b, const IrNode *v) {
    const char *value = e(b, v, 0);
    if (!quoted_text(v->ty, false)) return value;
    kit_add(&b->helpers, "repr");
    return md_format(b->A, "_mdc_str(%s)", value);
}

static Ex builtin(Py *b, const IrNode *x) {
    MdArena *A = b->A;
    const char *n = x->name;
    if (IS(n, "some") || IS(n, "set_items")) return e_(b, x->args.items[0]);   /* sorted(s), min(s), ... take the set */
    if (IS(n, "sum") && ir_teq(x->ty, T_INT)) {
        kit_add(&b->helpers, "i64");
        kit_add(&b->helpers, "isum");
        return (Ex){md_format(A, "_mdc_isum(%s)", args_text(b, &x->args)), PREC_ATOM};
    }
    if (IS(n, "sum")) {
        kit_add(&b->helpers, "fsum");
        return (Ex){md_format(A, "_mdc_fsum(%s)", args_text(b, &x->args)), PREC_ATOM};
    }
    if ((IS(n, "repr") || IS(n, "str")) && quoted_text(x->args.items[0]->ty, IS(n, "repr"))) {
        kit_add(&b->helpers, "repr");
        return (Ex){md_format(A, "_mdc_%s(%s)", n, args_text(b, &x->args)), PREC_ATOM};
    }
    if (IS(n, "print")) {
        IrStrs parts = {0};
        for (size_t i = 0; i < x->args.count; ++i) md_vec_push(&parts, display(b, x->args.items[i]));
        const char *s = md_format(A, "print(%s)", kit_join(A, &parts, ", "));
        md_vec_free(&parts);
        return (Ex){s, PREC_ATOM};
    }
    if (IS(n, "abs") && ir_teq(x->ty, T_INT)) {
        kit_add(&b->helpers, "i64");
        return (Ex){md_format(A, "_mdc_i64(abs(%s))", args_text(b, &x->args)), PREC_ATOM};
    }
    if (IS(n, "range")) {
        IrList a = {x->args.items, x->args.count, 0};
        if (const_is(a.items[2], 1)) {
            if (a.items[0]->k == IR_CONST && const_is(a.items[0], 0)) a = (IrList){x->args.items + 1, 1, 0};
            else a.count = 2;
            return (Ex){md_format(A, "range(%s)", args_text(b, &a)), PREC_ATOM};
        }
        const IrNode *st = a.items[2];
        return (Ex){md_format(A, "range(%s, %s, %s)", e(b, a.items[0], 0), e(b, a.items[1], 0),
                              step_arg(b, st, st->k == IR_CONST || (st->k == IR_NEG && st->operand->k == IR_CONST))),
                    PREC_ATOM};
    }
    if (IS(n, "enum_name") || IS(n, "enum_value"))
        return (Ex){md_format(A, "%s.%s", e(b, x->args.items[0], PREC_ATOM), n + 5), PREC_ATOM};
    if (IS(n, "read_line") || IS(n, "arguments") || IS(n, "read_text") || IS(n, "write_text") || IS(n, "file_exists"))
        kit_add(&b->helpers, "io");
    if (IS(n, "sqrt") || IS(n, "floor") || IS(n, "ceil")) {
        b->uses_math = true;
        return (Ex){md_format(A, "math.%s(%s)", n, args_text(b, &x->args)), PREC_ATOM};
    }
    if ((IS(n, "int") || IS(n, "float")) && ir_teq(x->args.items[0]->ty, T_STR)) {
        kit_add(&b->helpers, "text");
        b->uses_math = true;
        return (Ex){md_format(A, "_mdc_%s(%s)", n, args_text(b, &x->args)), PREC_ATOM};
    }
    if (IS(n, "float") && ir_teq(x->args.items[0]->ty, T_INT) && x->args.items[0]->k == IR_CONST) {
        const IrNode *c = x->args.items[0];
        double v = c->cv == CV_INT ? (double)c->i : c->cv == CV_BOOL ? (c->b ? 1.0 : 0.0) : c->f;
        return (Ex){kit_repr_float(A, v), PREC_ATOM};
    }
    return (Ex){md_format(A, "%s(%s)", n, args_text(b, &x->args)), PREC_ATOM};
}

/* Before Python 3.12 the expressions of an f-string can't hold a backslash, a `#` or the f-string's own quotes. */
static bool fits_fstring(const char *inner) {
    return !strpbrk(inner, "\\#\n") && !(strchr(inner, '"') && strchr(inner, '\'')) && *inner != '{';
}

/* An f-string, or "...".format(...) when an expression doesn't fit in one. */
static const char *fstring(Py *b, const IrNode *x) {
    MdArena *A = b->A;
    MdBuf out = {0};
    IrStrs values = {0};
    bool fits = true;
    for (size_t i = 0; i < x->parts.count; ++i)
        if (!x->parts.items[i].text) fits = fits && fits_fstring(display(b, x->parts.items[i].expr));
    md_buf_put(&out, fits ? "f\"" : "\"");
    for (size_t i = 0; i < x->parts.count; ++i) {
        const IrPart *part = &x->parts.items[i];
        if (part->text) {
            const char *t = kit_replace(A, part->text, "\\", "\\\\");
            t = kit_replace(A, t, "{", "{{");
            t = kit_replace(A, t, "}", "}}");
            t = kit_replace(A, t, "\"", "\\\"");
            t = kit_replace(A, t, "\n", "\\n");
            t = kit_replace(A, t, "\t", "\\t");
            t = kit_replace(A, t, "\r", "\\r");
            md_buf_put(&out, t);
        } else {
            const char *inner = display(b, part->expr);
            if (!fits) {
                md_vec_push(&values, inner);
                inner = "";
            } else if (strchr(inner, '"')) {
                inner = kit_replace(A, inner, "\"", "'");
            }
            md_buf_printf(&out, "{%s%s%s}", inner, part->spec && *part->spec ? ":" : "", part->spec ? part->spec : "");
        }
    }
    md_buf_putc(&out, '"');
    if (!fits) md_buf_printf(&out, ".format(%s)", kit_join(A, &values, ", "));
    md_vec_free(&values);
    char *s = md_buf_take(&out, A);
    md_buf_free(&out);
    return s;
}

static Ex e_(Py *b, const IrNode *x) {
    MdArena *A = b->A;
    switch (x->k) {
    case IR_BUILTIN:
        if (IS(x->name, "sorted_by") || IS(x->name, "min_by") || IS(x->name, "max_by"))
            return (Ex){md_format(A, "%.*s(%s)", (int)strlen(x->name) - 3, x->name,
                                  keyed_args(b, x->args.items[0], x->args.items[1], x->args.items[2], &x->kw)),
                        PREC_ATOM};
        return builtin(b, x);
    case IR_BUILTINMETHOD:
        if (IS(x->name, "sort_by"))
            return (Ex){md_format(A, "%s.sort(%s)", e(b, x->obj, PREC_ATOM),
                                  keyed_args(b, NULL, x->args.items[0], x->args.items[1], &x->kw)),
                        PREC_ATOM};
        if (x->op) {
            int p = IS(x->op, "-") ? PREC_ADD : 5;
            return (Ex){md_format(A, "%s %s %s", e(b, x->obj, p), x->op, e(b, x->args.items[0], p + 1)), p};
        }
        return (Ex){md_format(A, "%s.%s(%s)", e(b, x->obj, PREC_ATOM), x->name, args_text(b, &x->args)), PREC_ATOM};
    case IR_CONST: return (Ex){kit_repr_const(A, x), PREC_ATOM};
    case IR_NAME: return (Ex){IS(x->kind, "local") || IS(x->kind, "param") ? own(b, x->id) : x->id, PREC_ATOM};
    case IR_FIELDGET:
        if (ir_is_tuple_name(x->owner)) return (Ex){md_format(A, "%s[%s]", e(b, x->obj, PREC_ATOM), x->name + 1), PREC_ATOM};
        return (Ex){md_format(A, "%s.%s", e(b, x->obj, PREC_ATOM), x->name), PREC_ATOM};
    case IR_ENUMMEMBER: return (Ex){md_format(A, "%s.%s", x->enum_, x->member), PREC_ATOM};
    case IR_NEW:
        if (ir_is_tuple_name(x->cls)) return (Ex){md_format(A, "(%s)", args_text(b, &x->args)), PREC_ATOM};
        return (Ex){md_format(A, "%s(%s)", x->cls, call_args(b, &x->args, &x->kw, true)), PREC_ATOM};
    case IR_CALL: {
        const IrFunc *f = md_map_get(&b->m->funcs, x->func);
        return (Ex){md_format(A, "%s(%s)", function_name(b, x->func), call_args(b, &x->args, &x->kw, f && f->native)), PREC_ATOM};
    }
    case IR_METHODCALL: {
        const char *op = dunder_op(x->method);
        if (op) {
            int p = (IS(op, "==") || IS(op, "<") || IS(op, "<=") || IS(op, ">") || IS(op, ">=")) ? PREC_CMP : kit_prec(op);
            return (Ex){md_format(A, "%s %s %s", e(b, x->obj, p), op, e(b, x->args.items[0], p + 1)), p};
        }
        return (Ex){md_format(A, "%s.%s(%s)", e(b, x->obj, PREC_ATOM), x->method, call_args(b, &x->args, &x->kw, false)),
                    PREC_ATOM};
    }
    case IR_STATICCALL:
        return (Ex){md_format(A, "%s.%s(%s)", x->cls, x->method, call_args(b, &x->args, &x->kw, false)), PREC_ATOM};
    case IR_SUPERCALL: return (Ex){md_format(A, "super().%s(%s)", x->method, call_args(b, &x->args, &x->kw, false)), PREC_ATOM};
    case IR_SETLIT:
        return (Ex){x->elems.count ? md_format(A, "{%s}", args_text(b, &x->elems)) : "set()", PREC_ATOM};
    case IR_BINOP: {
        int p = kit_prec(x->op);
        if (ir_teq(x->ty, T_INT)) {
            kit_add(&b->helpers, "i64");
            if (IS(x->op, "**")) {
                kit_add(&b->helpers, "ipow");
                return (Ex){md_format(A, "_ipow(%s, %s)", e(b, x->left, 0), e(b, x->right, 0)), PREC_ATOM};
            }
            return (Ex){md_format(A, "_mdc_i64(%s %s %s)", e(b, x->left, p), x->op, e(b, x->right, p + 1)), PREC_ATOM};
        }
        if (IS(x->op, "**")) {
            return (Ex){md_format(A, "%s ** %s", e(b, x->left, p + 1), e(b, x->right, p)), p};
        }
        return (Ex){md_format(A, "%s %s %s", e(b, x->left, p), x->op, e(b, x->right, p + 1)), p};
    }
    case IR_COMPARE: {
        const char *op = x->op;
        if (IS(op, "==") && is_object(b, x->left->ty)) op = "is";
        else if (IS(op, "!=") && is_object(b, x->left->ty)) op = "is not";
        return (Ex){md_format(A, "%s %s %s", e(b, x->left, PREC_CMP + 1), op, e(b, x->right, PREC_CMP + 1)), PREC_CMP};
    }
    case IR_BOOLOP: {
        int p = kit_prec(x->op);
        IrStrs parts = {0};
        for (size_t i = 0; i < x->values.count; ++i) md_vec_push(&parts, e(b, x->values.items[i], p + 1));
        const char *s = kit_join(A, &parts, md_format(A, " %s ", x->op));
        md_vec_free(&parts);
        return (Ex){s, p};
    }
    case IR_NOT: return (Ex){md_format(A, "not %s", e(b, x->operand, PREC_NOT)), PREC_NOT};
    case IR_NEG:
        if (ir_teq(x->ty, T_INT)) {
            kit_add(&b->helpers, "i64");
            return (Ex){md_format(A, "_mdc_i64(-%s)", e(b, x->operand, PREC_NEG)), PREC_ATOM};
        }
        return (Ex){md_format(A, "-%s", e(b, x->operand, PREC_NEG)), PREC_NEG};
    case IR_IFEXP:
        return (Ex){md_format(A, "%s if %s else %s", e(b, x->then_x, 1), e(b, x->cond, 1), e(b, x->else_x, 0)), 0};
    case IR_INDEX: return (Ex){md_format(A, "%s[%s]", e(b, x->obj, PREC_ATOM), e(b, x->index, 0)), PREC_ATOM};
    case IR_SLICE:
        return (Ex){md_format(A, "%s[%s:%s]", e(b, x->obj, PREC_ATOM), x->lo ? e(b, x->lo, 0) : "",
                              x->hi ? e(b, x->hi, 0) : ""),
                    PREC_ATOM};
    case IR_LISTLIT: return (Ex){md_format(A, "[%s]", args_text(b, &x->elems)), PREC_ATOM};
    case IR_DICTLIT: {
        IrStrs parts = {0};
        for (size_t i = 0; i < x->keys.count; ++i)
            md_vec_push(&parts, md_format(A, "%s: %s", e(b, x->keys.items[i], 0), e(b, x->values.items[i], 0)));
        const char *s = md_format(A, "{%s}", kit_join(A, &parts, ", "));
        md_vec_free(&parts);
        return (Ex){s, PREC_ATOM};
    }
    case IR_FSTRING: return (Ex){fstring(b, x), PREC_ATOM};
    case IR_ISNONE:
        return (Ex){md_format(A, "%s is %sNone", e(b, x->operand, PREC_CMP + 1), x->negate ? "not " : ""), PREC_CMP};
    case IR_UNWRAP:
    case IR_UPCAST: return e_(b, x->operand);
    case IR_LISTCOMP:
        return (Ex){md_format(A, "[%s for %s in %s%s]", e(b, x->elem, 0), own(b, x->var), e(b, x->iter, 0),
                              x->cond ? md_format(A, " if %s", e(b, x->cond, 0)) : ""),
                    PREC_ATOM};
    case IR_ERRORMESSAGE: return (Ex){md_format(A, "%s.message", own(b, x->var)), PREC_ATOM};
    case IR_LAMBDA: {
        if (x->ref) return (Ex){function_name(b, x->ref), PREC_ATOM};
        IrStrs names = {0};
        for (size_t i = 0; i < x->params.count; ++i) md_vec_push(&names, own(b, x->params.items[i]->name));
        const char *params = kit_join(A, &names, ", ");
        md_vec_free(&names);
        return (Ex){md_format(A, "lambda%s%s: %s", *params ? " " : "", params, e(b, x->lbody, 0)), PREC_TERNARY};
    }
    case IR_CALLVALUE:
        return (Ex){md_format(A, "%s(%s)", e(b, x->callee, PREC_ATOM), args_text(b, &x->args)), PREC_ATOM};
    case IR_COPYOF:
        if (x->ty->kind == TY_SET) return (Ex){md_format(A, "set(%s)", e(b, x->operand, 0)), PREC_ATOM};
        if (nested(x->ty)) {
            kit_add(&b->helpers, "copy");
            return (Ex){md_format(A, "_copy(%s)", e(b, x->operand, 0)), PREC_ATOM};
        }
        return (Ex){md_format(A, "%s(%s)", x->ty->kind == TY_LIST ? "list" : "dict", e(b, x->operand, 0)), PREC_ATOM};
    case IR_RAW: return (Ex){x->code, x->prec};
    default: return (Ex){"None", PREC_ATOM};
    }
}

/* ------------------------------------------------------------------------------------------------ module */

static void glue(MdArena *A, const IrStrs *funcs, const IrStrs *dests, IrStrs *out) {
    if (!dests->count) return;
    const char *d = dests->items[0];
    size_t n = strlen(d);
    if (n < 3 || strcmp(d + n - 3, ".py") != 0) return;
    const char *mod = kit_replace(A, md_strndup(A, d, n - 3), "/", ".");
    md_vec_push(out, md_format(A, "from %s import %s", mod, kit_join(A, funcs, ", ")));
}

static const KitPack PACK = {"python", true, glue};

static bool any_class(const IrModule *m, bool (*test)(const IrClass *)) {
    md_map_each(&m->classes, ce) if (test(ce->value)) return true;
    return false;
}

static bool abstract_class(const IrClass *c) { return c->abstract; }

static const char *module_text(Py *b) {
    MdArena *A = b->A;
    const IrModule *m = b->m;
    KWriter *body = kw_new(A, NULL);
    b->w = body;
    md_map_each(&m->consts, ce) {
        IrConst *c = ce->value;
        kw_source(b->w, "#", b->spec, c->line);
        kw(b->w, "%s: %s = %s", c->name, type_py(A, c->type), e(b, c->value, 0));
    }
    if (m->consts.live) {
        kw_blank(b->w);
        kw_blank(b->w);
    }
    md_map_each(&m->enums, ee) enum_(b, ee->value);
    IrClassVec order = {0};
    ir_class_order(m, &order);
    for (size_t i = 0; i < order.count; ++i)
        if (!order.items[i]->is_tuple) cls(b, order.items[i]);   /* tuples are Python tuples */
    md_vec_free(&order);
    IrStrs top = {0}, native = {0};
    kit_native_source(A, m, &PACK, b->spec, "#", NULL, false, &top, &native);
    for (size_t i = 0; i < native.count; ++i) {
        if (*native.items[i]) kw_put(b->w, native.items[i]);
        else kw_blank(b->w);
    }
    if (m->natives.count) kw_blank(b->w);
    md_map_each(&m->funcs, fe) {
        IrFunc *f = fe->value;
        if (f->native) continue;
        const char *saved_spec = b->spec;
        b->spec = kit_func_source(b->A, f, saved_spec);
        kw_source(b->w, "#", b->spec, f->line);
        func(b, f);
        kw_blank(b->w);
        kw_blank(b->w);
        b->spec = saved_spec;
    }
    if (m->has_main) {
        const char *entry = md_map_has(&m->funcs, "main") ? "_mdc_main" : "main";
        kw(b->w, "def %s() -> None:", entry);
        kw_in(b->w);
        block(b, &m->main);
        kw_out(b->w);
        kw_blank(b->w);
        kw_blank(b->w);
        kw_put(b->w, "if __name__ == \"__main__\":");
        kw_in(b->w);
        kw_put(b->w, "try:");
        kw(b->w, "    %s()", entry);
        kw_put(b->w, "except MdcError as e:");
        kw_put(b->w, "    print(f\"error: {e.message}\", file=sys.stderr)");
        kw_put(b->w, "    sys.exit(1)");
        kw_put(b->w, "except AssertionError as e:");
        kw_put(b->w, "    sys.exit(f\"error: assertion failed: {e}\" if str(e) else \"error: assertion failed\")");
        kw_put(b->w, "except KeyError as e:");
        kw_put(b->w, "    sys.exit(f\"error: key not found: {e}\")");
        kw_put(b->w, "except (ArithmeticError, LookupError, ValueError) as e:");
        kw_put(b->w, "    sys.exit(f\"error: {e}\")");
        kw_out(b->w);
    }
    const char *body_text = kw_text(body);
    KWriter *head = kw_new(A, NULL);
    kw(head, "\"\"\"%s: generated by Algodown from %s. Do not edit: change the spec and rebuild.\"\"\"", m->name, b->spec);
    kw_put(head, "from __future__ import annotations");
    kw_empty(head);
    if (b->uses_math) kw_put(head, "import math");
    for (size_t i = 0; i < b->helpers.count; ++i)
        if (IS(b->helpers.items[i], "io")) kw_put(head, "import os");
    for (size_t i = 0; i < b->helpers.count; ++i)
        if (IS(b->helpers.items[i], "text")) kw_put(head, "import re");
    kw_put(head, "import sys");
    IrStrs variables = {0};
    md_map_each(&m->funcs, fe) type_variables(&((IrFunc *)fe->value)->tparams, &variables);
    md_map_each(&m->classes, ce) {
        IrClass *c = ce->value;
        if (c->is_tuple) continue;
        type_variables(&c->tparams, &variables);
        md_map_each(&c->methods, me) type_variables(&((IrFunc *)me->value)->tparams, &variables);
    }
    if (variables.count || strstr(body_text, "typing.")) kw_put(head, "import typing");
    if (any_class(m, abstract_class)) kw_put(head, "from abc import ABC, abstractmethod");
    if (any_class(m, ir_is_record))
        kw(head, "from dataclasses import dataclass%s", strstr(body_text, "_mdc_field(") ? ", field as _mdc_field" : "");
    if (m->enums.live) kw_put(head, "from enum import Enum");
    if (strstr(body_text, "Callable[")) kw_put(head, "from collections.abc import Callable");
    kw_empty(head);
    kw_empty(head);
    kw_put(head, "class MdcError(ValueError):");
    kw_put(head, "    \"\"\"An Algodown `Error`: raised with `raise Error(message)`, caught with `except Error as e`. A ValueError, so");
    kw_put(head, "    Python code in `## Native:` sections that catches ValueError also catches it.\"\"\"");
    kw_empty(head);
    kw_put(head, "    def __init__(self, message: str):");
    kw_put(head, "        super().__init__(message)");
    kw_put(head, "        self.message = message");
    kw_empty(head);
    kw_empty(head);
    kit_sort(&b->helpers);
    for (size_t i = 0; i < b->helpers.count; ++i) {
        const char *h = b->helpers.items[i];
        kw_put(head, IS(h, "i64") ? HELPER_I64 : IS(h, "isum") ? HELPER_ISUM :
                     IS(h, "fsum") ? HELPER_FSUM : IS(h, "repr") ? HELPER_REPR :
                     IS(h, "ipow") ? HELPER_IPOW : IS(h, "io") ? HELPER_IO : IS(h, "step") ? HELPER_STEP : IS(h, "text") ? HELPER_TEXT : HELPER_COPY);
        kw_empty(head);
        kw_empty(head);
    }
    const char *modules = version_modules(A);
    if (*modules) kw_put(head, modules);
    for (size_t i = 0; i < variables.count; ++i)
        kw(head, "%s = typing.TypeVar(\"%s\")", variable_name(b, variables.items[i]), variables.items[i]);
    if (variables.count) {
        kw_empty(head);
        kw_empty(head);
    }
    md_vec_free(&variables);
    return md_format(A, "%s\n%s", kw_text(head), body_text);
}

/* ---------------------------------------------------------------------------------------- names that clash */

static bool word_char(char c) { return c == '_' || isalnum((unsigned char)c) || (unsigned char)c >= 0x80; }

typedef struct {
    MdArena *A;
    const IrModule *m;
    MdMap builtin, renamed;      /* the words of the function being read: `sum`, and `sum_` as "sum" */
    MdMap *clashes;
} Clash;

static void clash_end(Clash *c) {
    for (size_t i = 0; PYTHON_NAMES[i]; ++i)
        if (md_map_has(&c->builtin, PYTHON_NAMES[i]) && md_map_has(&c->renamed, PYTHON_NAMES[i]))
            md_map_set(c->clashes, PYTHON_NAMES[i], (void *)PYTHON_NAMES[i]);
    md_map_free(&c->builtin);
    md_map_free(&c->renamed);
    c->builtin = c->renamed = (MdMap){0};
}

static void clash_word(Clash *c, const char *from, size_t n) {
    for (size_t i = 0; PYTHON_NAMES[i]; ++i) {
        const char *name = PYTHON_NAMES[i];
        size_t len = strlen(name);
        if (strncmp(from, name, len) != 0) continue;
        if (n == len + 1 && from[len] == '_') md_map_set(&c->renamed, name, (void *)name);
        if (n != len) continue;
        md_map_set(&c->builtin, name, (void *)name);
        const IrFunc *f = md_map_get(&c->m->funcs, name);   /* a function hides the name in the whole file */
        if (f && !f->native) md_map_set(c->clashes, name, (void *)name);
    }
}

/* Reads code up to the end of the text, or up to the `}` that ends a value in an f-string. Types are skipped: Python does
 * not evaluate them. */
static const char *clash_code(Clash *c, const char *p, bool value) {
    bool line = !value, def = false, type = false;
    int depth = 0;
    while (*p) {
        if (line) {                                          /* p is at the start of a line */
            const char *q = p + strspn(p, " ");
            line = type = false;
            depth = 0;
            def = md_starts_with(q, "def ");
            if (q - p <= 4 && (def || md_starts_with(q, "class ") || md_starts_with(q, "if __name__"))) clash_end(c);
            if (def) q += 4;
            const char *end = q;
            while (word_char(*end) || (*end == '.' && !def)) ++end;
            if (def) q = end;                                /* a method's own name hides nothing */
            else if (end > q && end[0] == ':' && end[1] == ' ') {   /* `name: type = value` */
                clash_word(c, q, end[-1] == '_' ? (size_t)(end - q) : 0);
                q = end + 2;
                while (*q && *q != '\n' && !md_starts_with(q, " = ")) ++q;
            }
            p = q;
            if (md_starts_with(q, "import ")) p += strcspn(q, "\n");   /* it uses nothing */
            continue;
        }
        if (*p == '\n') {
            line = depth == 0;
            ++p;
        } else if (*p == '#') {
            while (*p && *p != '\n') ++p;
        } else if (*p == '"' || *p == '\'') {
            char quote = *p;
            bool triple = p[1] == quote && p[2] == quote, f = p[-1] == 'f';
            for (p += triple ? 3 : 1; *p && !(*p == quote && (!triple || (p[1] == quote && p[2] == quote)));) {
                if (*p == '\\' && p[1]) p += 2;
                else if (f && *p == '{' && p[1] == '{') p += 2;
                else if (f && *p == '{') p = clash_code(c, p + 1, true);
                else ++p;
            }
            if (*p) p += triple ? 3 : 1;
        } else if (word_char(*p)) {
            const char *from = p;
            while (word_char(*p)) ++p;
            bool field = from[-1] == '.' || (*p == '=' && p[1] != '=');   /* `x.sum` and `f(sum=1)` */
            if (!type && !field) clash_word(c, from, (size_t)(p - from));
        } else {
            if (*p == '(' || *p == '[' || *p == '{') ++depth;
            if (*p == ')' || *p == ']' || *p == '}') {
                if (value && depth == 0) return p + 1;
                --depth;
            }
            if (def && depth <= 1) {
                if (*p == ':' || md_starts_with(p, "->")) type = true;
                else if (*p == ',' || *p == '=' || *p == ')') type = false;
            }
            ++p;
        }
    }
    return p;
}

/* text: the module written with an underscore after each of PYTHON_NAMES. `sum` in it is Python's own, `sum_` the
 * document's. The names of functions that have both, and of functions that hide a name the file uses. */
static void find_clashes(MdArena *A, const IrModule *m, const char *text, MdMap *clashes) {
    Clash c = {A, m, {0}, {0}, clashes};
    clash_code(&c, md_format(A, "\n%s", text) + 1, false);   /* it looks at the character before a word */
    clash_end(&c);
}

typedef struct {
    const IrModule *m;
    const char *spec;
    const MdFiles *out;
} EmitCtx;

static void data_expr(MdArena *a, MdBuf *out, const IrDataExpr *e) {
    md_buf_printf(out, "('%s', '%s'", e->op, e->type);
    if (e->value) {
        bool quote = IS(e->op, "col") || IS(e->type, "text");
        md_buf_printf(out, ", %s", quote ? kit_repr_str(a, e->value) : e->value);
    }
    for (size_t i = 0; i < 3 && e->args[i]; ++i) {
        md_buf_put(out, ", ");
        data_expr(a, out, e->args[i]);
    }
    md_buf_putc(out, ')');
}

static const char *data_script(MdArena *a, const IrData *data, const char *spec) {
    MdBuf out = {0};
    md_buf_put(&out, bk_runtime(md_runtime_files, MD_RUNTIME_FILE_COUNT, "pipeline.py"));
    md_buf_put(&out, "\n\n");
    md_buf_put(&out, version_modules(a));
    md_buf_put(&out, "PIPELINES = {\n");
    for (; data; data = data->next) {
        md_buf_printf(&out, "    # %s:%zu\n", spec, data->source_line);
        md_buf_printf(&out, "    %s: (%s, %zu, [\n", kit_repr_str(a, data->name),
                      kit_repr_str(a, data->source), data->source_line);
        for (const IrDataStep *s = data->steps; s; s = s->next) {
            md_buf_printf(&out, "        # %s:%zu\n", spec, s->line);
            md_buf_printf(&out, "        (%zu, '%s', %s, ", s->line, s->op, kit_repr_str(a, s->name));
            data_expr(a, &out, s->expr);
            md_buf_put(&out, "),\n");
        }
        md_buf_put(&out, "    ]),\n");
    }
    md_buf_put(&out, "}\n\nif __name__ == '__main__':\n    main(PIPELINES)\n");
    return md_buf_take(&out, a);
}

static void run(void *ctx, BkFail *fail) {
    (void)fail;
    EmitCtx *c = ctx;
    MdArena A = {0};
    const char *text;
    if (c->m->data) {
        text = data_script(&A, c->m->data, c->spec);
    } else {
        MdMap clashes = {0};
        Py all = {&A, c->m, c->spec, NULL, {0}, false, NULL}, b = {&A, c->m, c->spec, NULL, {0}, false, &clashes};
        find_clashes(&A, c->m, module_text(&all), &clashes);
        text = module_text(&b);
        md_map_free(&clashes);
    }
    bk_file(c->out, md_format(&A, "%s.py", c->m->name), text);
    md_arena_free(&A);
}

static bool emit_module(const IrModule *m, const char *spec_name, const MdFiles *out) {
    EmitCtx c = {m, spec_name, out};
    return bk_emit(out, run, &c);
}

ALGODOWN_GENERATOR_EXPORT bool ALGODOWN_LIBRARY_SYMBOL(const IrModule *m, const char *spec_name, const MdFiles *out) {
    return emit_module(m, spec_name, out);
}

static char *native_sig(const IrModule *m, const IrFunc *f) {
    MdArena A = {0};
    Py b = {&A, m, "", kw_new(&A, NULL), {0}, false, NULL};
    IrStrs ps = {0};
    for (size_t i = 0; i < f->params.count; ++i) md_vec_push(&ps, typed_param(&b, f->params.items[i], f->params.items[i]->name));
    const char *s = md_format(&A, "def %s(%s) -> %s", f->name, kit_join(&A, &ps, ", "), type_py(&A, f->ret));
    char *out = malloc(strlen(s) + 1);
    if (out) strcpy(out, s);
    md_vec_free(&ps);
    md_arena_free(&A);
    return out;
}

static char *python;
static char *file;

/* The interpreter: $PYTHON, else python3, else python (the reference runs its own sys.executable). */
static char *interpreter(const MdHost *host) {
    char *chosen = host->environment("PYTHON");
    if (chosen && *chosen) return chosen;
    free(chosen);
    chosen = host->find_program("python3");
    return chosen ? chosen : host->find_program("python");
}

static char *available(const MdHost *host) {
    char *found = interpreter(host);
    if (!found) return bk_strdup("needs python3 on PATH (or set PYTHON)");
    char *version = host->capture((const char *const[]){
        found, "-c", "import sys; sys.stdout.write('%d.%d' % sys.version_info[:2])", NULL});
    free(found);
    int major = 0, minor = 0;
    char *why = NULL;
    if (version && sscanf(version, "%d.%d", &major, &minor) == 2 && (major < 3 || (major == 3 && minor < 9))) {
        char buf[96];
        snprintf(buf, sizeof buf, "Python %d.%d is too old (needs 3.9+)", major, minor);
        why = bk_strdup(buf);
    }
    free(version);
    return why;
}

static MdRunCommands commands(const MdHost *host, const char *out_dir, const char *project, const char *const *extra) {
    (void)extra;
    free(python);
    free(file);
    python = interpreter(host);
    size_t n = strlen(out_dir) + strlen(project) + 5;
    file = malloc(n);
    if (file) snprintf(file, n, "%s/%s.py", out_dir, project);
    static const char *run_cmd[3];
    run_cmd[0] = python ? python : "python3";
    run_cmd[1] = file;
    run_cmd[2] = NULL;
    static const char *const env[] = {"PYTHONIOENCODING=utf-8", NULL};
    return (MdRunCommands){NULL, NULL, run_cmd, env};
}

static const char *const TAGS[] = {"py", NULL};

ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend backend = {
        ALGODOWN_BACKEND_ABI, "python", "Python", "0.1.0",
        "classes,inheritance,generics,enums,lists,dicts,sets,tuples,optionals,lambdas,errors,natives,data", "#", TAGS,
        NULL, NULL, NULL, true, emit_module, native_sig, NULL, available, commands, NULL};
    return &backend;
}
