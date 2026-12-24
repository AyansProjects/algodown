/* English steps (english.c, with mathtex.c inside them), through the full checker. An input that starts with
 * front matter is a whole spec; anything else becomes the numbered steps of Main, so the fuzzer spends its time
 * on sentences rather than on rediscovering the spec layout. */
#include "harness.h"
#include "../../../core/driver.h"
#include "../../../core/util.h"

#include <stdio.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    char *body = fuzz_text(data, size);
    if (!body) return 0;
    char *text = body;
    if (strncmp(body, "---", 3) != 0) {
        static const char head[] = "---\nproject: fuzz\n---\n\n## Main\n\n";
        text = malloc(sizeof head + strlen(body));
        if (!text) {
            free(body);
            return 0;
        }
        memcpy(text, head, sizeof head - 1);
        strcpy(text + sizeof head - 1, body);
    }
    MdArena arena = {0};
    MdError error;
    (void)md_check_full_candidate(&arena, text, &error);
    md_arena_free(&arena);
    if (text != body) free(text);
    free(body);
    return 0;
}
