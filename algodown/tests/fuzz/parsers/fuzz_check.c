/* A whole spec through both checkers: the full-language checker (driver.c and check*.c) and the scalar
 * frontend (frontend.c) that the scalar generators read. */
#define _POSIX_C_SOURCE 200809L /* fmemopen */
#include "harness.h"
#include "../../../core/driver.h"
#include "../../../core/frontend.h"
#include "../../../core/util.h"

#include <stdio.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char *text = fuzz_text(data, size);
    if (!text) return 0;
    MdArena arena = {0};
    MdError error;
    (void)md_check_full_candidate(&arena, text, &error);
    md_arena_free(&arena);

    FILE *input = fmemopen(text, strlen(text), "r");
    if (input) {
        MdSource source = {0};
        MdCheckError scalar_error = {0};
        (void)md_check_candidate(input, &source, &scalar_error);
        md_free_source(&source);
        fclose(input);
    }
    free(text);
    return 0;
}
