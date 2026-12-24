/* Spec loading (spec.c): front matter, sections, tables, fences and the errors they raise. */
#include "harness.h"
#include "../../../core/errors.h"
#include "../../../core/spec.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char *text = fuzz_text(data, size);
    if (!text) return 0;
    MdArena arena = {0};
    MdErrors errors = {0};
    errors.arena = &arena;
    MdTry frame;
    MD_TRY(&errors, frame) {
        (void)md_parse_spec(&arena, text, &errors);
        md_try_end(&errors, &frame);
    } else {
        (void)md_error_format(&arena, &frame.error, "fuzz.md");
    }
    for (size_t i = 0; i < errors.items.count; ++i) (void)md_error_format(&arena, &errors.items.items[i], "fuzz.md");
    md_vec_free(&errors.items);
    md_arena_free(&arena);
    free(text);
    return 0;
}
