/* Shared by the parser fuzz harnesses (algodown/tests/fuzz/parsers.sh). Each harness defines
 * LLVMFuzzerTestOneInput; libFuzzer drives it, or replay.c runs it once per file without libFuzzer.
 * The goal is no crash, hang or sanitizer report: a rejected input is fine, an abort is not. */
#ifndef ALGODOWN_FUZZ_HARNESS_H
#define ALGODOWN_FUZZ_HARNESS_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/* The input as a NUL-terminated string. The compiler reads text as C strings, so an input with a NUL byte is
 * cut there, as `Algodown` does when it reads a file. Inputs past 64 KiB are skipped: real specs are smaller,
 * and the fuzzer's time is better spent on structure than on length. */
static inline char *fuzz_text(const uint8_t *data, size_t size) {
    if (size > 65536) return NULL;
    char *text = malloc(size + 1);
    if (!text) return NULL;
    memcpy(text, data, size);
    text[size] = '\0';
    return text;
}

#endif
