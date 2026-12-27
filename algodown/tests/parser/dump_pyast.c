/* Prints algodown/core/pyparse.c's tree for a source file in dump_pyast.py's format.
 * Temporary: removed with the Python compiler (release plan, section D). */
#include "../../core/pyast.h"

#include <stdio.h>
#include <string.h>

static MdArena arena;

static bool no_position(PyKind kind) {
    return kind == PY_Module || kind == PY_arguments || kind == PY_comprehension || kind == PY_withitem ||
           kind == PY_match_case;
}

static bool is_expression(PyKind kind) {
    return kind >= PY_BoolOp && kind <= PY_Slice;
}

static void put_names(MdBuf *out, const char *field, PyNames names) {
    if (!names.count) return;
    md_buf_printf(out, " %s=", field);
    for (size_t i = 0; i < names.count; ++i) md_buf_printf(out, "%s%s", i ? "/" : "", names.items[i]);
}

static const char *ctx_name(PyCtx ctx) {
    return ctx == PY_Store ? "Store" : ctx == PY_Del ? "Del" : "Load";
}

static void put_constant(MdBuf *out, const char *field, const PyConst *c) {
    switch (c->kind) {
    case PY_C_NONE: md_buf_printf(out, " %s=NoneType:None", field); break;
    case PY_C_TRUE: md_buf_printf(out, " %s=bool:True", field); break;
    case PY_C_FALSE: md_buf_printf(out, " %s=bool:False", field); break;
    case PY_C_ELLIPSIS: md_buf_printf(out, " %s=ellipsis:Ellipsis", field); break;
    case PY_C_INT: md_buf_printf(out, " %s=int:%s", field, c->digits); break;
    case PY_C_FLOAT: md_buf_printf(out, " %s=float:%s", field, py_float_repr(&arena, c->floating)); break;
    case PY_C_COMPLEX: {
        PyNode node = {.kind = PY_Constant};
        node.u.Constant = *c;
        md_buf_printf(out, " %s=complex:%s", field, py_unparse(&arena, &node));
        break;
    }
    case PY_C_STR: md_buf_printf(out, " %s=str:%s", field, py_str_repr(&arena, c->text, c->size)); break;
    case PY_C_BYTES: {
        PyNode node = {.kind = PY_Constant};
        node.u.Constant = *c;
        md_buf_printf(out, " %s=bytes:%s", field, py_unparse(&arena, &node));
        break;
    }
    }
}

static void scalars(MdBuf *out, const PyNode *n) {
    switch (n->kind) {
    case PY_FunctionDef: case PY_AsyncFunctionDef: md_buf_printf(out, " name=%s", n->u.FunctionDef.name); break;
    case PY_ClassDef: md_buf_printf(out, " name=%s", n->u.ClassDef.name); break;
    case PY_AugAssign: md_buf_printf(out, " op=%s", py_op_name(n->u.AugAssign.op)); break;
    case PY_AnnAssign: md_buf_printf(out, " simple=%d", n->u.AnnAssign.simple ? 1 : 0); break;
    case PY_ImportFrom:
        if (n->u.ImportFrom.module) md_buf_printf(out, " module=%s", n->u.ImportFrom.module);
        md_buf_printf(out, " level=%d", n->u.ImportFrom.level);
        break;
    case PY_Global: case PY_Nonlocal: put_names(out, "names", n->u.Global.names); break;
    case PY_ExceptHandler:
        if (n->u.ExceptHandler.name) md_buf_printf(out, " name=%s", n->u.ExceptHandler.name);
        break;
    case PY_BoolOp: md_buf_printf(out, " op=%s", py_op_name(n->u.BoolOp.op)); break;
    case PY_BinOp: md_buf_printf(out, " op=%s", py_op_name(n->u.BinOp.op)); break;
    case PY_UnaryOp: md_buf_printf(out, " op=%s", py_op_name(n->u.UnaryOp.op)); break;
    case PY_Compare:
        md_buf_put(out, " ops=");
        for (size_t i = 0; i < n->u.Compare.comparators.count; ++i) {
            md_buf_printf(out, "%s%s", i ? "/" : "", py_op_name(n->u.Compare.ops[i]));
        }
        break;
    case PY_FormattedValue: md_buf_printf(out, " conversion=%d", n->u.FormattedValue.conversion); break;
    case PY_Constant:
        put_constant(out, "value", &n->u.Constant);
        if (n->u.Constant.string_kind) md_buf_printf(out, " kind=%s", n->u.Constant.string_kind);
        break;
    case PY_Attribute: md_buf_printf(out, " attr=%s ctx=%s", n->u.Attribute.attr, ctx_name(n->u.Attribute.ctx)); break;
    case PY_Subscript: md_buf_printf(out, " ctx=%s", ctx_name(n->u.Subscript.ctx)); break;
    case PY_Starred: md_buf_printf(out, " ctx=%s", ctx_name(n->u.Starred.ctx)); break;
    case PY_Name: md_buf_printf(out, " id=%s ctx=%s", n->u.Name.id, ctx_name(n->u.Name.ctx)); break;
    case PY_List: case PY_Tuple: md_buf_printf(out, " ctx=%s", ctx_name(n->u.List.ctx)); break;
    case PY_comprehension: md_buf_printf(out, " is_async=%d", n->u.comprehension.is_async ? 1 : 0); break;
    case PY_arg: md_buf_printf(out, " arg=%s", n->u.arg.arg); break;
    case PY_keyword: if (n->u.keyword.arg) md_buf_printf(out, " arg=%s", n->u.keyword.arg); break;
    case PY_alias:
        md_buf_printf(out, " name=%s", n->u.alias.name);
        if (n->u.alias.asname) md_buf_printf(out, " asname=%s", n->u.alias.asname);
        break;
    case PY_MatchSingleton: put_constant(out, "value", &n->u.MatchSingleton.value); break;
    case PY_MatchStar: if (n->u.MatchStar.name) md_buf_printf(out, " name=%s", n->u.MatchStar.name); break;
    case PY_MatchMapping: if (n->u.MatchMapping.rest) md_buf_printf(out, " rest=%s", n->u.MatchMapping.rest); break;
    case PY_MatchClass: put_names(out, "kwd_attrs", n->u.MatchClass.kwd_attrs); break;
    case PY_MatchAs: if (n->u.MatchAs.name) md_buf_printf(out, " name=%s", n->u.MatchAs.name); break;
    case PY_TypeVar: case PY_ParamSpec: case PY_TypeVarTuple: md_buf_printf(out, " name=%s", n->u.TypeVar.name); break;
    default: break;
    }
}

static void put_escaped(MdBuf *out, const char *text) {
    for (const char *p = text; *p; ++p) {
        if (*p == '\\') md_buf_put(out, "\\\\");
        else if (*p == '\n') md_buf_put(out, "\\n");
        else md_buf_putc(out, *p);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: dump_pyast FILE [eval]\n");
        return 2;
    }
    char *source = md_read_file(argv[1], NULL);
    if (!source) {
        fprintf(stderr, "can't read %s\n", argv[1]);
        return 2;
    }
    bool eval = argc > 2 && strcmp(argv[2], "eval") == 0;
    PySyntaxError error = {0};
    PyNode *tree = eval ? py_parse_expression(&arena, source, &error) : py_parse(&arena, source, &error);
    if (!tree) {
        printf("error %d %s\n", error.lineno, error.msg);
        return 0;
    }
    PyNodeVec nodes = {0};
    py_walk(tree, &nodes);
    PyNodeVec pieces = {0};
    for (size_t i = 0; i < nodes.count; ++i) {
        PyNode *n = nodes.items[i];
        if (n->kind == PY_JoinedStr) {
            for (size_t k = 0; k < n->u.JoinedStr.values.count; ++k) md_vec_push(&pieces, n->u.JoinedStr.values.items[k]);
        }
        if (n->kind == PY_FormattedValue && n->u.FormattedValue.format_spec) md_vec_push(&pieces, n->u.FormattedValue.format_spec);
    }
    MdBuf out = {0};
    for (size_t i = 0; i < nodes.count; ++i) {
        PyNode *n = nodes.items[i];
        bool piece = false;
        for (size_t k = 0; k < pieces.count && !piece; ++k) piece = pieces.items[k] == n;
        md_buf_put(&out, py_kind_name(n->kind));
        if (no_position(n->kind) || piece) md_buf_put(&out, " -");
        else md_buf_printf(&out, " %d:%d-%d:%d", n->lineno, n->col_offset, n->end_lineno, n->end_col_offset);
        PyNodeVec children = {0};
        py_children(n, &children);
        md_buf_printf(&out, " %zu", children.count);
        md_vec_free(&children);
        scalars(&out, n);
        if (is_expression(n->kind)) {
            md_buf_put(&out, " | ");
            put_escaped(&out, py_unparse(&arena, n));
        }
        md_buf_putc(&out, '\n');
    }
    md_buf_put(&out, "unparse\n");
    md_buf_put(&out, py_unparse(&arena, tree));
    md_buf_putc(&out, '\n');
    fwrite(out.data, 1, out.length, stdout);
    md_buf_free(&out);
    md_vec_free(&nodes);
    md_vec_free(&pieces);
    free(source);
    md_arena_free(&arena);
    return 0;
}
