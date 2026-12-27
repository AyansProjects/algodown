/* The fenced-code parser (pyparse.c) and its unparser: whole modules and single expressions. Whatever parses
 * must unparse, and the unparsed text must parse again (ast.unparse's promise). */
#include "harness.h"
#include "../../../core/pyast.h"

#include <stdio.h>

static void round_trip(MdArena *arena, PyNode *tree, bool expression) {
    char *again = py_unparse(arena, tree);
    PySyntaxError error = {0};
    PyNode *reparsed = expression ? py_parse_expression(arena, again, &error) : py_parse(arena, again, &error);
    if (!reparsed) {
        fprintf(stderr, "unparsed text does not parse (%s, line %d):\n%s\n", error.msg ? error.msg : "?",
                error.lineno, again);
        abort();
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char *text = fuzz_text(data, size);
    if (!text) return 0;
    MdArena arena = {0};
    PySyntaxError error = {0};
    PyNode *module = py_parse(&arena, text, &error);
    if (module) round_trip(&arena, module, false);
    PyNode *expression = py_parse_expression(&arena, text, &error);
    if (expression) round_trip(&arena, expression, true);
    md_arena_free(&arena);
    free(text);
    return 0;
}
