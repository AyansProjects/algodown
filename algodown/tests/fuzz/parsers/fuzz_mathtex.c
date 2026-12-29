/* LaTeX maths in English steps (mathtex.c): `$...$` and `$$...$$` bodies. */
#include "harness.h"
#include "../../../core/english.h"
#include "../../../core/pyast.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char *text = fuzz_text(data, size);
    if (!text) return 0;
    MdArena arena = {0};
    const char *error = NULL;
    for (int modern = 0; modern < 2; ++modern) {
        PyNode *tree = md_parse_math(&arena, text, modern != 0, &error);
        if (tree) (void)py_unparse(&arena, tree);
    }
    md_arena_free(&arena);
    free(text);
    return 0;
}
