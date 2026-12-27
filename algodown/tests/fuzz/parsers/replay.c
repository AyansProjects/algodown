/* Runs a fuzz harness once on each file named on the command line, without libFuzzer: the regression inputs
 * under algodown/tests/parser/regressions replay with any C11 compiler (conformance.sh does this). */
#include "harness.h"

#include <stdio.h>

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        FILE *file = fopen(argv[i], "rb");
        if (!file) {
            perror(argv[i]);
            return 1;
        }
        uint8_t *data = NULL;
        size_t size = 0, capacity = 0;
        for (;;) {
            if (size == capacity) {
                capacity = capacity ? capacity * 2 : 4096;
                uint8_t *grown = realloc(data, capacity);
                if (!grown) {
                    fclose(file);
                    free(data);
                    return 1;
                }
                data = grown;
            }
            size_t got = fread(data + size, 1, capacity - size, file);
            if (!got) break;
            size += got;
        }
        fclose(file);
        LLVMFuzzerTestOneInput(data, size);
        free(data);
    }
    return 0;
}
